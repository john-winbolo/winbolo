/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          SDL3 ImGui Menu Bar
*Filename:      sdl3imgui.cpp
*Purpose:
*  Implements the ImGui menu bar rendered into the SDL3
*  mirror window.  Uses imgui_impl_sdl3 +
*  imgui_impl_sdlrenderer3 backends.
*
*  Menu items call functions in winbolo.c directly
*  instead of posting Win32 WM_COMMAND messages.
*
*  Include order: SDL3 → ImGui → bolo headers
*  (SDL3 must precede bolo headers to avoid #pragma pack
*  assertion failures inside SDL3 internal headers).
*********************************************************/

/* MSVC: include crtdbg before SDL to avoid _malloca redefinition warning */
#ifdef _MSC_VER
#include <crtdbg.h>
#endif

/* WinSock2 must precede SDL3 (which pulls in windows.h) on Win32 */
#ifdef _WIN32
#include <WinSock2.h>
#endif

/* Apple: need TARGET_OS_IOS for viewport guards */
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(__APPLE__) && TARGET_OS_IOS
#include "ios_drops.h"  /* iosDropsForgetLink: a link the game has handled */
#elif defined(__ANDROID__)
#include "../../android/android_drops.h"  /* androidDropsForgetLink: the same */
#endif

/* SDL3 before bolo headers — see note above */
#include <SDL3/SDL.h>

#include <cctype>   /* toupper — country-code normalization */
#include <cmath>    /* lroundf, fabsf — the scenario panel's resize drag */
#include <cstdlib>  /* bsearch — country-name lookup */
#include <cstring>  /* strcmp — bsearch comparator */

#include "../../common/wb_log.h"
#include "../../common/debug_switches.h"

/* ImGui */
#include "imgui.h"
#include "../imgui_theme.h"
#include "../imgui_fonts.h"
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

/* Bolo types (included after SDL3 to avoid #pragma pack conflicts) */
extern "C" {
#include "global.h"    /* BYTE, bool, FALSE/TRUE */
#include "client_sim.h" /* labelLen, lblNone/lblShort/lblLong via client_enums.h */
#include "wire_limits.h" /* PACKET_MAX_CHAT_MESSAGE */
#include "../gamefront.h"
#include "../lang.h"
#include "../sound.h"  /* soundPlayEffect — lobby game-start jingle (wasm seam) */
#if defined(WINBOLO_VOICE)
#include "../voice.h"  /* voiceGetTalkingMap / voiceIsPlayerMuted — mic icons */
#endif
}

/* Maps an uppercased alpha-2 code to its localized STR_COUNTRY_* name id
 * (generated; sorted by code for bsearch). Needs langid + STR_COUNTRY_*
 * from lang.h above. */
#include "countries.inc"

/* Our own header */
#include "sdl3imgui.h"
#include "view3d_switch.h"
#include "view3d_setting.h"
#include "input_gate.h"
#include "sdl3draw.h"
#include "overview_view.h"
#if defined(WINBOLO_SCENE3D)
#include "scene3d_view.h"
#include "scene3d_inset.h"
#include "scene3d_handover.h"
#include "scene3d_freecam.h"
#include "scene3d_prep.h"     /* SCENE3D_PREP_*: the loading screen's steps */
#include "scene3d_vram.h"   /* the Video memory (3D view) row */
#include "scene3d_photo.h"
#include "scene3d_marks.h"  /* the build square, the respawn ring's ground */
#include "skin_turntable_3d.h"  /* the Settings panel's skin turntable */
#include "../../logviewer/game_view3d.h"  /* lv_view3dHandoverBack */
#elif defined(__EMSCRIPTEN__)
extern "C" {
#include "../../wasm/web3d.h"  /* web3dPictureUp: the 3D view in the frame */
}
/* The marks over the web client's 3D picture and its preparation bar. */
#include "scene3d/scene3d_view.h"
#include "scene3d/scene3d_prep.h"
#endif
#include "fullscreen_key.h"  /* what Alt+Enter does */
#include "settings_shortcut.h"  /* the Settings key, Ctrl+comma / Cmd+comma */
#include "key_claims.h"     /* keyIsClaimedByGame */
#include "tileloader.h"
#include "luabrainshandler.h"
#include "flags.h"
#include "glyphs.h"
#include "ping_overlay.h"
#include "scenario_panel_draw.h" /* the shared drawer behind the scenario panel */
#include "scenario_panel_arrow.h" /* SCN_PANEL_WORLD_PER_SQUARE, the needle_to targets */
#include "../scn_panel_prefs.h"  /* pop-out rows and the lost-window rule */
#include "dialogs/imgui_keycap.h"
/* The lobby's visibility value renderer and the preset table, so the
 * in-game info panel names a server's rules in the same words and
 * shapes the lobby does. At file scope: it pulls in imgui.h, whose
 * templates do not compile with C linkage. */
#include "dialogs/lobby/lobby_internal.h"

extern "C" {
#include "client_net.h"
#include "client_command.h" /* CMD_PLAYER_PAUSE: a refused player pause */
#include "../clientmutex.h" /* the overview's render reads sim state */
#include "../../server/server_lifecycle.h"
#include "../../server/threads.h"
}
#include "client_frontend_pause.h"  /* clientFrontPauseIsOn: the player's own pause */
#include "client_frontend_pause_control.h"  /* clientFrontPauseControl */
#include "client_frontend_common.h"  /* clientFrontPopupPausesGame */
#include "tutorial_maps.h"           /* tutorialMapsPopupMayOpen */
#include "client_frontend_cpu.h"
#include "gpu_usage.h"            /* the Graphics card block's system figures */  /* clientFrontCpuGet: the CPU Usage rows */

/* Include input.h for keyItems — SDL3 already included, safe here */
extern "C" {
#include "input.h"
#include "build_cursor.h"
#include "cursor.h"            /* cursorWarpWorks */
#include "input_touch.h"
#include "input_gamepad.h"
#include "input_source.h"
#include "../ui_mode.h"
#include "../../steam/steam_input_actions.h"
#include "../../steam/steam_wrapper.h"  /* steam_workshop_available — the Workshop tab */
}
#include "tank_label.h"    /* the voice glyph beside a name in the 3D view */

#include "sdl3imgui_tablet.h"
#include "nanosvg.h"
#include "nanosvgrast.h"
#include "dialogs/imgui_dialog_utils.h"
#include "dialogs/imgui_deck_pause.h"
#include "dialogs/imgui_tutorial_overlay.h"
#include "tutorial_text.h"   /* tutorialExpandTextPlain */
#include "dialogs/imgui_keyboard.h"
#include "dialogs/imgui_quickchat.h"
#include "dialogs/imgui_controller_prompt.h"
#include "dialogs/imgui_controller_disconnect.h"
#include "imgui_steam_nav.h"
#include "dialogs/imgui_server_address.h"
#include "dialogs/server_address_parse.h"  /* parseServerAddressPaste, formatServerAddressHostPort */
#include "dialogs/dialog_footer.h"
#include "dialogs/imgui_keysetup.h"
#include "dialogs/imgui_settings.h"
#if defined(WINBOLO_SCENE3D)
#include "dialogs/imgui_autoq.h"   /* the automatic 3D quality check */
#endif
#if defined(WINBOLO_FRAME_GRAPH)
#include "dialogs/imgui_frame_graph.h"  /* the frame-time graph over the game */
#endif
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
#include "dialogs/imgui_display_mode.h"  /* the Keep box, and the kind applied after the frame */
#endif
#include "dialogs/imgui_settings_rows.h"
#include "dialogs/imgui_settings_workshop.h"  /* declarations only; the call is
                                                 desktop-only, like the module */
#include "dialogs/imgui_about.h"
#include "dialogs/imgui_nav_outline.h"
#include "dialogs/imgui_lobby.h"
#include "platform/mac_menubar.h"

extern "C" void windowSetQuitting(void);
#ifdef __EMSCRIPTEN__
extern "C" void windowLeaveGame(void);
#endif

/* Network type enum values come from client_enums.h via client_sim.h */

/* -------------------------------------------------------
 * External C linkage: data-source functions for info windows.
 * Declared here to avoid pulling in headers with #pragma pack
 * after SDL3 is already compiled.
 * ------------------------------------------------------- */
extern "C" int  drawGetFrameRate(void);
/* Dialog helpers — declared without pulling in pragma-pack headers */
/* gameFrontSetGameOptions: now provided by gamefront.h */
extern "C" void utilStripName(char *name);

/* Key setup helpers */
extern "C" void windowGetKeys(keyItems *value);
extern "C" void windowSetKeys(keyItems *value);
extern "C" bool useAutoslow;
extern "C" bool useAutohide;
extern "C" void windowKeyPressed(struct ClientSim *cs, int keyCode);
extern "C" void inputTouchSetAbsoluteSteering(bool enabled);
extern "C" bool inputTouchGetAbsoluteSteering(void);

/* -------------------------------------------------------
 * Zoom constants (mirrors winbolo.h values).
 * Re-defined here to avoid pulling in the full Win32
 * winbolo.h header.
 * ------------------------------------------------------- */
#ifndef ZOOM_FACTOR_NORMAL
#define ZOOM_FACTOR_NORMAL 1
#define ZOOM_FACTOR_DOUBLE 2
#define ZOOM_FACTOR_TRIPLE 3
#define ZOOM_FACTOR_QUAD   4
#define ZOOM_FACTOR_CUSTOM 0
#endif

/* MENU_BAR_HEIGHT comes from winbolo.h, through gamefront.h. */

/* -------------------------------------------------------
 * External C linkage: function + globals defined in
 * winbolo.c / gamefront.c that we need for the menu bar.
 * ------------------------------------------------------- */

/* Direct menu command handlers in winbolo.c */
extern "C" void windowShowGunsight_toggle(struct ClientSim *cs);
extern "C" void windowAutomaticScrolling_toggle(struct ClientSim *cs);
extern "C" void windowSmoothScrolling_toggle(void);
extern "C" void windowShowPillLabels_toggle(struct ClientSim *cs);
extern "C" void windowShowBaseLabels_toggle(struct ClientSim *cs);
extern "C" void windowSoundEffects_toggle(void);
extern "C" void windowBackgroundSoundChange_toggle(void);
extern "C" void windowSoundKeepalive(void);
extern "C" void windowSetSoundVolume(int pct);
extern "C" void windowMenuAllowNewPlayers_toggle(struct ClientSim *cs);
extern "C" void windowMenuNewswire_toggle(struct ClientSim *cs);
extern "C" void windowMenuAssistant_toggle(struct ClientSim *cs);
extern "C" void windowMenuAI_toggle(struct ClientSim *cs);
extern "C" void windowMenuNetwork_toggle(struct ClientSim *cs);
extern "C" void windowMenuNetworkDebug_toggle(struct ClientSim *cs);
extern "C" void windowLabelOwnTank_toggle(struct ClientSim *cs);
extern "C" void imguiWinbolonetDrawSection(bool inGame);
extern "C" void imguiWinbolonetReset(void);
extern "C" void windowSetMessageLabelLen(struct ClientSim *cs, labelLen newLen);
extern "C" void windowSetTankLabelLen(struct ClientSim *cs, labelLen newLen);
extern "C" void windowSetFrameRate(int newFrameRate, bool setTimer);
extern "C" void windowZoomChange(BYTE amount, bool fromDragResize = false);
extern "C" void windowComputeAspectCorrectSize(int actualW, int actualH, int actualX, int actualY,
                                                int *outW, int *outH, int *outX, int *outY);
extern "C" void windowNewGame(void);
extern "C" void windowQuit(void);
extern "C" void windowFullScreenChoose(bool on);
extern "C" void windowSaveMap(struct ClientSim *cs);
extern "C" void windowSuspendBackground(struct ClientSim *cs);
extern "C" void windowResumeForeground(struct ClientSim *cs);
extern "C" void windowControllerLostPause(struct ClientSim *cs, bool active);
extern "C" void windowDeckPause(struct ClientSim *cs, bool active);
extern "C" void windowTutorialPause(struct ClientSim *cs, bool active);
extern "C" void windowUserPause(struct ClientSim *cs, bool active);
extern "C" void windowSettingsPause(struct ClientSim *cs, bool active);
/* The tutorial overlay's open state as windowTutorialPause last heard it:
   the render path's edge-detect, and the round-end close, which lifts the
   pause itself. */
static bool s_lastTutorialPause = false;
/* When the render path first found the player's memory of the map empty, 0
   while it has something in it: how long a popup that pauses the game has
   waited for the first look at the map (tutorialMapsPopupMayOpen). */
static Uint64 s_popupMapUnseenSince = 0;

extern "C" bool showGunsight;
extern "C" bool autoScrollingEnabled;
extern "C" bool smoothScrollingEnabled;
extern "C" bool letterboxBarsGray;
extern "C" bool showPillLabels;
extern "C" bool showBaseLabels;
extern "C" int  frameRate;
extern "C" labelLen labelMsg;
extern "C" labelLen labelTank;
extern "C" bool labelSelf;
extern "C" BYTE zoomFactor;
extern "C" bool allowNewPlayers;
extern "C" bool soundEffects;
extern "C" void soundSetMuted(bool mute);
extern "C" bool backgroundSound;
extern "C" bool useSoundKeepalive;
extern "C" int  soundVolume;
extern "C" bool showNewswireMessages;
extern "C" bool showAssistantMessages;
extern "C" bool showAIMessages;
extern "C" bool showNetworkStatusMessages;
extern "C" bool showNetworkDebugMessages;

/* Device presets are defined in imgui_dialog_utils.h (shared with dialogs) */
#include "dialogs/imgui_dialog_utils.h"
#include "dialogs/imgui_nav_outline.h"

/* -------------------------------------------------------
 * Module state
 * ------------------------------------------------------- */
static SDL_Window   *s_window   = nullptr;
static SDL_Renderer *s_renderer = nullptr;

/* A texture may only be drawn through the renderer that created it, and the
 * players pop-out window has its own renderer, so the icon textures and the
 * flag cache are kept per renderer. Two are enough: the game window, and the
 * one pop-out that draws textures. The other pop-outs draw only text, so they
 * never load a slot of their own.
 *
 * s_popOutRenderer is the renderer of the pop-out currently being drawn,
 * set by popOutBeginFrame and cleared by popOutEndFrame; NULL means the game
 * window is drawing. */
#define ICON_SLOT_MAIN   0
#define ICON_SLOT_POPOUT 1
#define ICON_SLOT_COUNT  2
static SDL_Renderer *s_popOutRenderer = nullptr;

/* The renderer the current draw goes to. */
static SDL_Renderer *activeRenderer(void) {
    if (s_popOutRenderer) return s_popOutRenderer;
    return s_renderer ? s_renderer : sdl3DrawGetRenderer();
}

/* Texture slot the current draw reads from. */
static int activeIconSlot(void) {
    return s_popOutRenderer ? ICON_SLOT_POPOUT : ICON_SLOT_MAIN;
}

/* UI scale applied to the main in-game ImGui context (font + style), set in
   sdl3ImguiSetup.  Dialog seed/min sizes and the window minimum multiply by
   this so they track the scaled font.  1.0 until setup runs. */
static float s_uiScale = 1.0f;

/* Brain settings window state */
static bool              s_brainSettingsOpen    = false;
static LuaBrainSetting  *s_brainSettings        = nullptr;
static int               s_brainSettingsCount   = 0;

/* Info panel visibility — rendered as ImGui windows within the main context */
static bool s_showSysInfo  = false;
static bool s_showNetInfo  = false;
static bool s_showGameInfo = false;
static bool s_showSendMsg  = false;
static bool s_showPlayersPanel = false;
/* Defined next to sdl3ImguiShowPlayersPanel, which it belongs with;
 * declared here because the Players menu asks it thousands of lines
 * earlier. */
static bool playersPanelShown(void);
/* Width one players-panel row needs, measured from the rows drawn last frame
   and used as the panel's resize minimum. 0 until the panel has drawn once. */
static float s_playersPanelNeedW = 0.0f;

/* Deferred zoom change — the reconfigure mutates the live renderer, so it must
   not run mid-frame; store the requested value and apply it after the frame
   ends. 255 = no pending change. */
static BYTE s_pendingZoom = 255;
static bool s_pendingZoomFromResize = false;  /* True if zoom change came from resize snap */

/* Deferred full screen change, for the same reason: -1 = no pending change,
   0 = leave full screen, 1 = enter it. */
static signed char s_pendingFullScreen = -1;

/* Suppress auto-switch to Custom on the next resize event.  Set before
   programmatic SDL_SetWindowSize so the resulting event doesn't trigger
   an unwanted mode change. */
static bool s_suppressAutoCustom = false;

/* True while user is dragging the window border (between WM_ENTERSIZEMOVE
   and WM_EXITSIZEMOVE).  Suppresses auto-switch to Custom during drag. */
static bool s_inModalResize = false;

/* Optional extra render callback (used by Android for players panel) */
static sdl3ImguiExtraRenderFn s_extraRenderFn = nullptr;

/* Set true when a mouse click lands outside all ImGui windows (game area).
   Cleared each frame after use to reset ImGui nav focus so that menu open/close
   does not restore focus to the Send Message window. */
static bool s_clearNavFocus = false;

/* Set when a panel/chat opens; the render loop retracts any open menu-bar
   dropdown on the next authority pass so the two don't render active at once. */
static bool s_closeMenuPopups = false;

/* Player slot state — updated by frontEndSetPlayer / frontEndClearPlayer */
#define MAX_PLAYERS 16
/* These rows index ClientSim state sized by MAX_TANKS (the ping band, for
 * one). A local define drifting past it would silently render every extra
 * slot grey rather than fail. */
static_assert(MAX_PLAYERS <= MAX_TANKS, "player rows exceed ClientSim slots");
static char     s_playerName[MAX_PLAYERS][PLAYER_NAME_LEN] = {};  /* display copy */
static char     s_playerCountry[MAX_PLAYERS][3] = {};      /* 2-char ISO country code + NUL */
static bool     s_playerEnabled[MAX_PLAYERS]  = {};
static bool     s_playerChecked[MAX_PLAYERS]  = {};
static uint16_t s_playerPing[MAX_PLAYERS] = {};
static uint8_t  s_playerClientType[MAX_PLAYERS] = {};
static uint8_t  s_playerFlags[MAX_PLAYERS] = {};

/* WBN/Steam icon textures. The WBN-verified shield is drawn procedurally
 * (imguiShieldBadge / imguiDrawSpinningShield) rather than from a texture, so
 * there is no s_iconWbnVerified — the Mac menubar loads its own copy of
 * shield.svg for native Cocoa drawing. */
static SDL_Texture *s_iconSteam[ICON_SLOT_COUNT] = {};
/* The chip that marks a computer player, wherever one is named: the players
 * panel, the in-game player menu, the lobby list, the recap, and the tank
 * label on the map. It replaced a brain, which said the same thing in a
 * second symbol — the lobby already marked its bot rows with this glyph
 * (lobby_assets.cpp), so the game had two. data/ui/brain.svg is no longer
 * drawn anywhere. */
static SDL_Texture *s_iconBotChipGreen[ICON_SLOT_COUNT] = {};
static SDL_Texture *s_iconBotChipRed[ICON_SLOT_COUNT]   = {};
/* Large chip rasterization used for tank-label overlays, kept as a surface
 * because the label textures it per renderer (main window, pop-out
 * overview). The small s_iconBotChip is rasterized at WBN_ICON_RASTER_PX for
 * the player-popup / renderPlayerName paths, and the tank label asks for a
 * height the zoom decides (~16-48 px). Kept separate because the label needs
 * a renderer-free surface, not because of the size — both rasterize past the
 * size they are drawn at so the blit is a (sharp) downscale. */
static SDL_Surface *s_iconBotChipSurfGreen = nullptr;
static SDL_Surface *s_iconBotChipSurfRed   = nullptr;

/* Who this client is allied with, mirrored per frame so code with no
 * ClientSim can ask. The tank labels are the reason: a bot's chip on the map
 * is the green one or the red one, and tankLabelFactsLive (tank_label_live.c),
 * which fills a label's facts, is handed a player number and nothing else.
 * Refreshed in sdl3ImguiPumpAndRender, which does get a sim, the way
 * s_playerFlags mirrors the flags.
 *
 * Written on the main thread, read on the render thread, unsynchronised —
 * the same shape s_playerFlags already has (tankLabelFactsLive reads that one
 * the same way). Safe in practice for the same reasons: plain bools, so no torn
 * value, and the worst a race costs is a label one frame behind on whose
 * side a bot is. Do not widen this to anything that has to be read as a
 * set. */
static bool s_playerIsAlly[MAX_PLAYERS] = {};
/* Skull for the players panel's death counter columns. Its own copy of
 * data/ui/skull.svg rather than the lobby's — that one lives in the lobby's
 * icon cache behind lobbyIcons(), which is lobby-internal. */
static SDL_Texture *s_iconSkull[ICON_SLOT_COUNT] = {};
/* The smart-ping mute toggle's two states, for the players panel. The plain
 * pin the centre of the ping pie sends, and that same pin slashed. Outside
 * the voice test below for the reason the skull is: hiding a player's pings
 * is not a voice feature and ships in -DWINBOLO_VOICE=OFF builds too.
 *
 * Loaded here as white alpha masks through imguiLoadSvgIconWhite, not through
 * pingIconTexture: that cache rasterises for the map at the view's own scale
 * and hands back the kind table's colour, where this cell needs one icon at
 * the badge run's size that it tints itself, dim or red, from the mute
 * state. */
static SDL_Texture *s_iconPing[ICON_SLOT_COUNT]      = {};
static SDL_Texture *s_iconPingMuted[ICON_SLOT_COUNT] = {};
/* The gear in the scenario panel's top-right corner, which opens that
 * panel's settings window. data/ui/settings.svg, the same gear the tablet
 * frontend puts on its settings tab, so one build does not say "settings"
 * with two different shapes. A white alpha mask like the skull, because the
 * corner grips tint themselves dim or bright from whether the pointer is on
 * them and a tint multiplier cannot brighten an authored colour. */
static SDL_Texture *s_iconScnPanelGear[ICON_SLOT_COUNT] = {};
/* The speaker. Outside the voice guard because the lobby's visibility table
 * draws it for the positional sound column in every build; the players
 * panel's voice states below use it too. */
static SDL_Texture *s_iconSpeaker[ICON_SLOT_COUNT]      = {};
#if defined(WINBOLO_VOICE)
/* Voice state icons for the players panel. Which shape is drawn says which
 * end the state belongs to: a speaker for the states about playback here —
 * a remote player idle, talking, or muted by this client — and a microphone
 * for the states about capture at the other end, no microphone or muted
 * their own. Talking and idle share the speaker under different tints,
 * because the difference between them is momentary and a shape change would
 * read as flicker. */
static SDL_Texture *s_iconMic[ICON_SLOT_COUNT]          = {};
static SDL_Texture *s_iconMicMuted[ICON_SLOT_COUNT]     = {};
static SDL_Texture *s_iconMicOff[ICON_SLOT_COUNT]       = {};
/* The own row with voice switched off on this client: a separate icon from
 * no microphone, because the fix is different — a setting, not a device. */
static SDL_Texture *s_iconMicDisabled[ICON_SLOT_COUNT]  = {};
static SDL_Texture *s_iconSpeakerMuted[ICON_SLOT_COUNT] = {};
/* The local player's slot, read once a frame in sdl3ImguiPumpAndRender — the
 * only place here with a ClientSim to ask. PLAYER_SELF_UNKNOWN rather than 0
 * until it has been read: a zero would make slot 0 the local player for a
 * frame, and at join that is exactly the frame in which a real player sits
 * there and would have their icon blanked. */
#define PLAYER_SELF_UNKNOWN 0xFFu
static unsigned char s_selfPlayerNum = PLAYER_SELF_UNKNOWN;
/* Voice icon tints. Declared here rather than beside NO_TINT/SUPPORTER_TINT
 * further down the file because the players panel is rendered above them.
 * Talking is the only one that has to catch the eye mid-game; the rest sit
 * back so a panel full of idle rows is not a wall of colour. */
static const ImVec4 MIC_TINT_NORMAL  = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
static const ImVec4 MIC_TINT_TALKING = ImVec4(0.30f, 1.00f, 0.40f, 1.00f);
static const ImVec4 MIC_TINT_MUTED   = ImVec4(1.00f, 0.35f, 0.35f, 1.00f);
static const ImVec4 MIC_TINT_DIM     = ImVec4(1.00f, 1.00f, 1.00f, 0.40f);
/* The resting shape only while a player muted here is talking: the same red
 * held back so the pulsing fill drawn over it has something to show against,
 * the way the talking speaker's green wells up inside a dim glyph. A muted
 * player who is silent keeps the flat MIC_TINT_MUTED. Not MIC_TINT_DIM —
 * that is white, and a red row washing out to white and back as someone
 * speaks reads as a change of state rather than as an animation. */
static const ImVec4 MIC_TINT_MUTED_DIM = ImVec4(1.00f, 0.35f, 0.35f, 0.40f);
/* The two dials for that pulse, if it reads wrong on screen. The period is a
 * second and a bit, slow enough to carry the rhythm of speech rather than
 * blink like a warning light. The floor is how empty the glyph gets at the
 * bottom of each sweep: a fill that reached zero would read as "they have
 * stopped", which is the one thing this is here to say they have not. */
static const float MIC_PULSE_PERIOD_SEC = 1.25f;
static const float MIC_PULSE_FLOOR      = 0.35f;
/* What sdl3ImguiCreateMicIconSurface will rasterize at. Below the floor the
 * glyph is unreadable whatever we do; the ceiling is well past the largest
 * size the game view asks for and stops a degenerate layout turning into a
 * huge allocation. */
#define MIC_ICON_MIN_PX 8
#define MIC_ICON_MAX_PX 256
#endif
static bool s_wbnIconsLoaded[ICON_SLOT_COUNT] = {};
/* The badge run beside a player name — platform, WBN shield, Steam, the bot
 * chip, the smart-ping mute cell, the mic cell and the country flag — has two
 * sizes, and they are not the same number.
 *
 * WBN_ICON_DRAW_PX is what a badge is drawn at: one font size, which is what
 * the config cog beside it and the tank badge in front of it already use, so
 * the run lands the same height as everything else on the row. It was a flat
 * 14 px, and that is where the lobby's mic reading small next to the cog came
 * from: the row's font is 18 px at 1x and grows with the UI scale, where the
 * badge stayed 14 whatever the scale was.
 *
 * WBN_ICON_RASTER_PX is what the SVGs are rasterised at — past the largest
 * size the run is ever drawn at (the dialog font tops out at 20 * 2.5), so a
 * draw is a sharp downscale rather than a blurred upscale. flags.c (44) and
 * WBN_ICON_TANK_LABEL_SIZE below already size their art this way.
 *
 * WBN_ICON_BASE_PX is only an aspect reference now: the country flag keeps
 * the proportion it had against a 14 px badge, since a flag is wider than it
 * is tall and should not become a square. */
#define WBN_ICON_BASE_PX 14
#define WBN_ICON_RASTER_PX 64
#define WBN_ICON_TANK_LABEL_SIZE 48

float sdl3ImguiWbnIconPx(void) { return ImGui::GetFontSize(); }

void sdl3ImguiFlagSize(float *outW, float *outH) {
    const float k = sdl3ImguiWbnIconPx() / (float)WBN_ICON_BASE_PX;
    if (outW) *outW = (float)FLAG_WIDTH * k;
    if (outH) *outH = (float)FLAG_HEIGHT * k;
}

static void ensureWbnIconsLoaded(void) {
    int slot = activeIconSlot();
    if (s_wbnIconsLoaded[slot]) return;
    s_wbnIconsLoaded[slot] = true;
    SDL_Renderer *r = activeRenderer();
    s_iconSteam[slot]   = imguiLoadSvgIconWhite(r, "data/ui/steam.svg", WBN_ICON_RASTER_PX);
    /* The bot badge in a player row: the same two chips the lobby marks its
     * bot rows with (lobby_assets.cpp loads the same pair), so one game does
     * not say "computer player" with a chip in one list and a brain in
     * another.
     *
     * Through imguiLoadSvgIcon, which KEEPS the artwork's own colours —
     * unlike every other badge here, which goes through the ...White variant
     * and arrives as a flat alpha mask to be tinted. These two are not flat:
     * each is gold pins around a dark body with a coloured die in the middle.
     * Forced white, all of that collapses into one silhouette, and tinting
     * the silhouette green or red gives a solid blob rather than the chip
     * the lobby draws. Two files, drawn as authored, is what the art is for.  */
    s_iconBotChipGreen[slot] = imguiLoadSvgIcon(r, "data/ui/bot-cpu-green.svg",
                                                WBN_ICON_RASTER_PX);
    s_iconBotChipRed[slot]   = imguiLoadSvgIcon(r, "data/ui/bot-cpu-red.svg",
                                                WBN_ICON_RASTER_PX);
    /* Outside the voice test below: the counter columns that draw this are
     * not a voice feature and ship in -DWINBOLO_VOICE=OFF builds too. */
    s_iconSkull[slot]   = imguiLoadSvgIconWhite(r, "data/ui/skull.svg", WBN_ICON_RASTER_PX);
    /* Ping-mute toggle, outside the voice test with the skull. */
    s_iconPing[slot]      = imguiLoadSvgIconWhite(r, "data/ui/ping/standard.svg",
                                                  WBN_ICON_RASTER_PX);
    s_iconPingMuted[slot] = imguiLoadSvgIconWhite(r, "data/ui/ping/standard-muted.svg",
                                                  WBN_ICON_RASTER_PX);
    /* The scenario panel's settings grip, outside the voice guard with the
     * skull and the ping for the same reason: a scenario panel is drawn in
     * every build. */
    s_iconScnPanelGear[slot] = imguiLoadSvgIconWhite(r, "data/ui/settings.svg",
                                                     WBN_ICON_RASTER_PX);
    /* The speaker, outside the voice guard: the lobby's visibility table
     * draws it in every build. */
    s_iconSpeaker[slot]      = imguiLoadSvgIconWhite(r, "data/ui/speaker.svg",       WBN_ICON_RASTER_PX);
#if defined(WINBOLO_VOICE)
    s_iconMic[slot]          = imguiLoadSvgIconWhite(r, "data/ui/mic.svg",           WBN_ICON_RASTER_PX);
    s_iconMicMuted[slot]     = imguiLoadSvgIconWhite(r, "data/ui/mic-muted.svg",     WBN_ICON_RASTER_PX);
    s_iconMicOff[slot]       = imguiLoadSvgIconWhite(r, "data/ui/mic-off.svg",       WBN_ICON_RASTER_PX);
    s_iconMicDisabled[slot]  = imguiLoadSvgIconWhite(r, "data/ui/mic-disabled.svg",  WBN_ICON_RASTER_PX);
    s_iconSpeakerMuted[slot] = imguiLoadSvgIconWhite(r, "data/ui/speaker-muted.svg", WBN_ICON_RASTER_PX);
#endif
    /* Renderer-free, so they are loaded once for every slot rather than
     * rasterized again per renderer. */
    /* Colour-keeping, unlike every other surface here: the tank label only
     * alpha-mods its icon and never colour-mods it — which is why a country
     * flag keeps its colours out on the map — so a chip loaded as a white
     * mask would draw white there while the flag beside it did not. */
    if (!s_iconBotChipSurfGreen) {
        s_iconBotChipSurfGreen = imguiLoadSvgIconSurface("data/ui/bot-cpu-green.svg",
                                                         WBN_ICON_TANK_LABEL_SIZE);
    }
    if (!s_iconBotChipSurfRed) {
        s_iconBotChipSurfRed = imguiLoadSvgIconSurface("data/ui/bot-cpu-red.svg",
                                                       WBN_ICON_TANK_LABEL_SIZE);
    }
    WB_LOG_DEBUG(WB_LOG_CAT_GUI, "[WBN ICONS] slot=%d steam=%p chip=%p chipSurf=%p renderer=%p s_renderer=%p drawRenderer=%p",
            slot, (void *)s_iconSteam[slot],
            (void *)s_iconBotChipRed[slot], (void *)s_iconBotChipSurfRed,
            (void *)r, (void *)s_renderer, (void *)sdl3DrawGetRenderer());
}

/* How much of a full-height skull the builder-deaths header's second sprite
 * takes. That header is a builder with a skull after it, and at full height
 * the pair is wide enough that the column reads as two columns with a number
 * under only one of them. Drawn small the skull marks the builder rather than
 * standing beside it as an equal. */
#define PLAYERS_SKULL_BADGE_SCALE 0.6f

/* Skull for the players panel's death counter columns, drawn square and
 * tinted to the text colour so it sits with the other header art rather than
 * shouting. `scale` is a fraction of text height: 1.0 for the deaths column,
 * which stands alone, and PLAYERS_SKULL_BADGE_SCALE where it only marks the
 * builder beside it. Returns false when the asset is missing, which is the
 * caller's cue to fall back to the column's written label. */
static bool playersPanelDrawSkull(float scale = 1.0f) {
    SDL_Texture *skull = s_iconSkull[activeIconSlot()];
    if (!skull) return false;
    float sz = ImGui::GetTextLineHeight() * scale;
    ImGui::ImageWithBg((ImTextureID)skull, ImVec2(sz, sz),
                       ImVec2(0, 0), ImVec2(1, 1),
                       ImVec4(0, 0, 0, 0),
                       ImGui::GetStyleColorVec4(ImGuiCol_Text));
    return true;
}

/* A pop-out's own copy of the tile sheet, for the counter-column sprites.
 * The game's sheet belongs to the game window's renderer and cannot be drawn
 * through any other, so a pop-out that wants the map art builds its own.
 * Keyed on the renderer as well as held in a single static: the pop-out icon
 * slot is shared by every pop-out window, and the textures in it belong to
 * whichever one built them, so a different pop-out becoming the active
 * renderer has to rebuild. Keyed on the tiles generation too, so a skin or a
 * Tile Detail change reaches this copy the same way it reaches the game's own
 * sheet. The game's sheet scale is deliberately not a key: this copy is built
 * at a fixed size for icons drawn at text height, not at the size the map is
 * drawn at, so a scale change has nothing to say about it. Like the overview's
 * sheet, the keys are recorded before the build is attempted, so a build that
 * failed is not retried every frame. */
static SDL_Texture  *s_tilesPopOut         = nullptr;
static SDL_Renderer *s_tilesPopOutRenderer = nullptr;
static unsigned int  s_tilesPopOutGen      = 0;

/* The tile sheet the current draw can read from: the game's own while the
 * game window is drawing, the pop-out's copy otherwise. NULL when there is no
 * sheet at all, which is the caller's cue to print written labels instead.
 *
 * The copy is built at twice the 1x tile size so the sprites are a downscale
 * at the text heights they are drawn at rather than a blow-up. Source coords
 * stay in 1x units either way: UVs normalised against the 1x reference size
 * (TILE_FILE_X/Y) address a sheet assembled at any scale. */
static SDL_Texture *activeTilesTexture(void) {
    if (!s_popOutRenderer) return sdl3DrawGetTilesTexture();

    unsigned int gen = sdl3DrawGetTilesGeneration();
    if (s_tilesPopOutRenderer == s_popOutRenderer && s_tilesPopOutGen == gen) {
        return s_tilesPopOut;
    }

    if (s_tilesPopOut) {
        SDL_DestroyTexture(s_tilesPopOut);
        s_tilesPopOut = nullptr;
    }
    s_tilesPopOutRenderer = s_popOutRenderer;
    s_tilesPopOutGen      = gen;

    SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * 2);
    if (!sheet) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "[PopOut] tileLoaderBuildSheet failed");
        return nullptr;
    }
    s_tilesPopOut = SDL_CreateTextureFromSurface(s_popOutRenderer, sheet);
    SDL_DestroySurface(sheet);
    if (!s_tilesPopOut) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "[PopOut] SDL_CreateTextureFromSurface failed: %s",
                     SDL_GetError());
        return nullptr;
    }
    SDL_SetTextureBlendMode(s_tilesPopOut, SDL_BLENDMODE_BLEND);
    return s_tilesPopOut;
}

/* The size one of those sprites is drawn at. Shared with the column-width
 * arithmetic, which has to reserve exactly what the draw will take.
 *
 * Two rules, and the second is the one that is easy to miss.
 *
 * FIRST: these are pixel art off the map's tile sheet, so the scale is a
 * WHOLE multiple of the source and never a fraction. Stretching a sprite to
 * the text line height, which is what this did, resamples it unevenly — some
 * source rows land on one destination pixel and their neighbours on two, so a
 * symmetric sprite comes out lopsided and a sprite only three pixels wide
 * loses a third of itself to the rounding. Whole multiples give every source
 * pixel the same size.
 *
 * SECOND: one multiple for the whole sheet, derived from the TILE, not a
 * separate multiple per sprite off the line height. A per-sprite multiple
 * looks right at one UI scale and falls apart at the next, because the two
 * sprites divide the line differently: at scale 1.0 the line is 18 px, and
 * floor(18/16) leaves a tile at 16 while floor(18/4) takes the 3x4 builder to
 * 24 — the little man drawn half again as tall as a pillbox. Sizing every
 * sprite against the tile's own multiple instead keeps them in the proportion
 * the map draws them in, at every scale.
 *
 * So: pick k from the tile, then give each sprite the whole multiple that
 * best fills that same height. A 16 px tile and a 3x4 builder both come out
 * one tile tall, and both scale together when the UI scale changes.
 *
 * "Whole multiple" is of the LOGICAL tile — 16 units as tiles.h numbers the
 * sheet — not of the sheet's texels: the sheet itself is rasterised at
 * gSheetScale (sdl3draw.c), so at some zooms one does not divide the other
 * and the blit resamples anyway. This removes the fractional scaling that is
 * ours to remove; it does not promise a texel-exact blit.
 *
 * Note the font is 18 * uiScale (see imguiLoadBoloFont), so the line is 18 px
 * at scale 1.0 and a tile is drawn slightly SHORTER than the text beside it.
 * That is the honest trade: a 16 px sprite in an 18 px line, rather than a
 * 1.125x stretch that duplicates two rows out of sixteen. */
static ImVec2 atlasIconSizeFor(int srcW, int srcH) {
    const float h = ImGui::GetTextLineHeight();
    if (srcW <= 0 || srcH <= 0) return ImVec2(h, h);
    /* The tile's multiple sets the target height for everything on the sheet. */
    float kTile = ImFloor(h / (float)TILE_SIZE_Y);
    if (kTile < 1.0f) kTile = 1.0f;
    const float targetH = kTile * (float)TILE_SIZE_Y;
    /* ...and each sprite takes the whole multiple that best fills it. */
    float k = ImFloor(targetH / (float)srcH);
    if (k < 1.0f) k = 1.0f;
    return ImVec2((float)srcW * k, (float)srcH * k);
}

/* imguiDrawAtlasIcon against a sheet the caller names: the shared helper
 * reads the game window's sheet directly, which is the one thing a pop-out
 * cannot do. Source coords and extents are in 1x units, normalised against
 * the 1x reference size, so the game's sheet and the pop-out's are addressed
 * the same way whatever scale each was assembled at.
 *
 * Sizing is atlasIconSizeFor's, above — whole multiples off the tile, not the
 * stretch-to-text-height this helper used to do. The nearest-sampling bracket
 * is the shared helper's, for the same two reasons: the icons are pixel art,
 * and the game's live sheet would otherwise keep whatever sampler the backend
 * last bound it with. */
static void drawAtlasIconFrom(SDL_Texture *tex, int srcX, int srcY,
                              int srcW, int srcH) {
    if (!tex || srcW <= 0 || srcH <= 0) return;
    const ImVec2 sz = atlasIconSizeFor(srcW, srcH);
    /* Start the sprite on a whole pixel as well as size it in whole pixels.
     * The column arithmetic places these at fractional x, and a whole-multiple
     * sprite started half a pixel along is sampled off the grid again — which
     * is the same ragged edge, just moved. */
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(IM_TRUNC(at.x), IM_TRUNC(at.y)));
    ImVec2 uv0((float)srcX / TILE_FILE_X, (float)srcY / TILE_FILE_Y);
    ImVec2 uv1((float)(srcX + srcW) / TILE_FILE_X,
               (float)(srcY + srcH) / TILE_FILE_Y);
    imguiPushNearestSampling();
    ImGui::Image((ImTextureID)tex, sz, uv0, uv1);
    imguiPopNearestSampling();
}

/* Platform icon textures, indexed by ClientType. UNKNOWN slot stays NULL. */
static SDL_Texture *s_iconPlatform[ICON_SLOT_COUNT][CLIENT_TYPE_COUNT] = {};
static bool s_platformIconsLoaded[ICON_SLOT_COUNT] = {};

static void ensurePlatformIconsLoaded(void) {
    int slot = activeIconSlot();
    if (s_platformIconsLoaded[slot]) return;
    s_platformIconsLoaded[slot] = true;
    SDL_Renderer *r = activeRenderer();
    /* Force white so platform icons read against the dark ImGui background
     * regardless of each SVG's authored fill (mac.svg=#888, windows.svg=#000…). */
    s_iconPlatform[slot][CLIENT_TYPE_UNKNOWN]   = nullptr;
    s_iconPlatform[slot][CLIENT_TYPE_WINDOWS]   = imguiLoadSvgIconWhite(r, "data/ui/windows.svg",    WBN_ICON_RASTER_PX);
    s_iconPlatform[slot][CLIENT_TYPE_LINUX]     = imguiLoadSvgIconWhite(r, "data/ui/linux.svg",      WBN_ICON_RASTER_PX);
    s_iconPlatform[slot][CLIENT_TYPE_MACOS]     = imguiLoadSvgIconWhite(r, "data/ui/mac.svg",        WBN_ICON_RASTER_PX);
    s_iconPlatform[slot][CLIENT_TYPE_IOS]       = imguiLoadSvgIconWhite(r, "data/ui/ios.svg",        WBN_ICON_RASTER_PX);
    s_iconPlatform[slot][CLIENT_TYPE_ANDROID]   = imguiLoadSvgIconWhite(r, "data/ui/android.svg",    WBN_ICON_RASTER_PX);
    s_iconPlatform[slot][CLIENT_TYPE_STEAMDECK] = imguiLoadSvgIconWhite(r, "data/ui/steam-deck.svg", WBN_ICON_RASTER_PX);
    s_iconPlatform[slot][CLIENT_TYPE_WEB]       = imguiLoadSvgIconWhite(r, "data/ui/globe.svg",      WBN_ICON_RASTER_PX);
}

/* Free one renderer's copies of every icon and let them be loaded again.
 * Must run while that renderer is still alive. */
static void destroyIconSlot(int slot) {
    if (s_iconSteam[slot]) { SDL_DestroyTexture(s_iconSteam[slot]); s_iconSteam[slot] = nullptr; }
    if (s_iconBotChipGreen[slot]) { SDL_DestroyTexture(s_iconBotChipGreen[slot]); s_iconBotChipGreen[slot] = nullptr; }
    if (s_iconBotChipRed[slot]) { SDL_DestroyTexture(s_iconBotChipRed[slot]); s_iconBotChipRed[slot] = nullptr; }
    if (s_iconSkull[slot]) { SDL_DestroyTexture(s_iconSkull[slot]); s_iconSkull[slot] = nullptr; }
    /* Outside the voice guard with the skull: the ping-mute toggle is not a
     * voice feature and is loaded in every build, so it has to be freed in
     * every build too. */
    if (s_iconPing[slot]) { SDL_DestroyTexture(s_iconPing[slot]); s_iconPing[slot] = nullptr; }
    if (s_iconPingMuted[slot]) { SDL_DestroyTexture(s_iconPingMuted[slot]); s_iconPingMuted[slot] = nullptr; }
    if (s_iconScnPanelGear[slot]) { SDL_DestroyTexture(s_iconScnPanelGear[slot]); s_iconScnPanelGear[slot] = nullptr; }
    /* Outside the voice guard: the lobby's visibility table draws the speaker
     * in every build. */
    if (s_iconSpeaker[slot]) { SDL_DestroyTexture(s_iconSpeaker[slot]); s_iconSpeaker[slot] = nullptr; }
#if defined(WINBOLO_VOICE)
    if (s_iconMic[slot]) { SDL_DestroyTexture(s_iconMic[slot]); s_iconMic[slot] = nullptr; }
    if (s_iconMicMuted[slot]) { SDL_DestroyTexture(s_iconMicMuted[slot]); s_iconMicMuted[slot] = nullptr; }
    if (s_iconMicOff[slot]) { SDL_DestroyTexture(s_iconMicOff[slot]); s_iconMicOff[slot] = nullptr; }
    if (s_iconMicDisabled[slot]) { SDL_DestroyTexture(s_iconMicDisabled[slot]); s_iconMicDisabled[slot] = nullptr; }
    if (s_iconSpeakerMuted[slot]) { SDL_DestroyTexture(s_iconSpeakerMuted[slot]); s_iconSpeakerMuted[slot] = nullptr; }
#endif
    s_wbnIconsLoaded[slot] = false;
    for (int i = 0; i < CLIENT_TYPE_COUNT; i++) {
        /* Entry may alias another (e.g. WEB → globe.svg), but each load returns a
         * distinct SDL_Texture so destroying every one is safe. */
        if (s_iconPlatform[slot][i]) {
            SDL_DestroyTexture(s_iconPlatform[slot][i]);
            s_iconPlatform[slot][i] = nullptr;
        }
    }
    s_platformIconsLoaded[slot] = false;
}

/* Settings panel state */
static bool s_showSettings       = false;
/* The Settings panel is to come up on its 3D tab. */
static bool s_settingsWant3dTab  = false;
extern "C" void sdl3ImguiOpenSettings3dTab(void);
/* Set by sdl3ImguiOpenSettings when the panel was already open: the next
   frame raises it to the front and expands it if it was collapsed. */
static bool s_settingsRaise      = false;
/* Set when the in-game UI-scale combo changes; the main render loop
   rebuilds the font atlas + style at a safe point (between Present and the
   next NewFrame) rather than mid-frame. */
static bool s_pendingUiScaleRebuild = false;
/* Set when the Settings Skin combo changes; the main render loop reloads the
   tile sheet and sound set at the same safe point, since gameFrontReloadSkins
   destroys and rebuilds the tile texture. */
static bool s_pendingSkinReload = false;
static bool s_wbnInitialised     = false;

/* Modal dialog state */
static bool s_closeAllPopups     = false;

static bool s_showChangeName     = false;
static char s_changeNameBuf[PLAYER_NAME_LEN] = "";

static bool s_showAllianceOpen   = false;
static char s_alliancePlayerName[PLAYER_NAME_LEN] = "";
static BYTE s_alliancePlayerNum  = 0;
static bool s_allianceVisible     = false;

static bool alliancePendingGet(const char **nameOut, BYTE *numOut) {
    if (!s_allianceVisible) return false;
    if (nameOut) *nameOut = s_alliancePlayerName;
    if (numOut)  *numOut  = s_alliancePlayerNum;
    return true;
}
static void allianceClearPending(void) { s_allianceVisible = false; }

/* "Join Game?" confirmation when a winbolo:// URL is received mid-game */
static bool s_showJoinConfirm       = false;
static char s_joinConfirmUrl[512]   = "";
static char s_joinConfirmAddr[256]  = "";
static int  s_joinConfirmPort       = 0;

/* Key Setup modal state is owned by imgui_keysetup.cpp now —
 * trigger via imguiKeySetupOpenInGame, render each frame via
 * imguiKeySetupRenderInGamePopup, route key-capture scancodes
 * through imguiKeySetupHandleInGameScancode. This file used to
 * carry a parallel copy of the form + state; the two diverged
 * (Auto Slowdown not persisting from the in-game popup was the
 * symptom) so it was consolidated into the standalone dialog's
 * module. */

/* Gamepad rebind working state.  Mirrors s_keySetupKeys / s_keySetupWaiting:
   the dialog populates s_keySetupGamepadBindings on open, mutates it as
   the player rebinds, commits on OK, and discards on Cancel.  Waiting
   action is GP_ACT_COUNT when no capture is pending; otherwise the
   slot field selects which slot (primary or secondary) the next
   captured input writes to.  s_keySetupTrigArmed[] tracks whether
   each trigger needs to release-then-press to count (true when the
   trigger was already pulled at Change-click time, so the first
   cross-up-from-below is a real player action and not a spurious
   match against held state). */
static GamepadBindings s_keySetupGamepadBindings;
static int             s_keySetupGamepadWaitingAction = (int)GP_ACT_COUNT;
static GamepadSlot     s_keySetupGamepadWaitingSlot   = GP_SLOT_PRIMARY;
static bool            s_keySetupTrigArmed[2]         = { true, true };

/* Send Message panel state */
enum SendMsgRecipient { kSendAll = 0, kSendAllies, kSendNearby, kSendSelected };
static int    s_sendMsgRecipient  = kSendAll;
/* Sized to match the wire payload cap (PACKET_MAX_CHAT_MESSAGE bytes) used by
 * the CMD_CHAT body inside a PACKET_COMMAND_TICK frame (submitted via
 * clientSimSubmitCommand, applied by the CMD_CHAT dispatcher arm), + 1
 * for NUL. ImGui's InputText caps insertions at sizeof(buf) and rejects
 * a whole UTF-8 codepoint that would overflow rather than splitting it,
 * so this is the limit users see in the dialog too. */
static char   s_sendMsgBuf[PACKET_MAX_CHAT_MESSAGE + 1] = "";
static Uint64 s_sendMsgCooldownEnd = 0;   /* SDL_GetTicks() value; 0 = not in cooldown */
static bool   s_sendMsgFocusInput = false; /* Set true to focus the text input next frame */
static int    s_sendMsgFocusFrames = 0;
static bool   s_sendMsgHideNav = false;
static bool   s_showCtrlSendMsg    = false; /* controller-mode simplified send dialog open */
static bool   s_pendingCtrlSendMsg = false; /* deferred OpenPopup (must run during render) */
#define SEND_MSG_WAIT_MS 2000

/* Alliance request cooldown */
static Uint64 s_allianceReqCooldownEnd = 0; /* SDL_GetTicks() value; 0 = not in cooldown */
#define ALLIANCE_REQ_WAIT_MS 5000

bool sdl3ImguiAllianceReqInCooldown(void) {
    return (s_allianceReqCooldownEnd != 0 && SDL_GetTicks() < s_allianceReqCooldownEnd);
}

void sdl3ImguiNoteAllianceRequested(void) {
    s_allianceReqCooldownEnd = SDL_GetTicks() + ALLIANCE_REQ_WAIT_MS;
}

/* Whether each of the two alliance actions can be used right now.
 *
 * One answer for every surface that offers the pair — the players panel, the
 * Players menu and the WinBolo menu. Each of those used to work it out for
 * itself, and they did not agree: the WinBolo menu greyed Request on a ranked
 * game only, ignoring whether anyone was selected or a request was still in
 * its cooldown, and it never greyed Leave at all. So the same action could be
 * live in one menu and dead in another at the same moment, and clicking the
 * live one did nothing. Three callers, one rule.
 *
 * Cheap enough to call per frame per surface: one pass over MAX_PLAYERS. */
typedef struct {
    bool canRequest;  /* someone ticked, none in flight, and alliances allowed */
    bool canLeave;    /* you are in an alliance to leave */
    bool rankedGame;  /* alliances off entirely — also drives the explanation */
} AllianceActionState;

static AllianceActionState allianceActionState(ClientSim *cs) {
    AllianceActionState st = {};
    BYTE self   = clientSimGetMyPlayerNum(cs);
    bool picked = false;
    st.rankedGame = clientSimGetLobbyRanked(cs);
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (!s_playerEnabled[i] || i == (int)self) continue;
        /* An ally cannot also be a request target, which is why this is an
         * else: ticking someone you are already allied with is not a request. */
        if (clientSimIsPlayerAlly(cs, self, (BYTE)i)) st.canLeave = true;
        else if (s_playerChecked[i])                  picked     = true;
    }
    st.canRequest = picked && !sdl3ImguiAllianceReqInCooldown() && !st.rankedGame;
    return st;
}

/* -------------------------------------------------------
 * Pop-out window support (desktop only)
 * Each pop-out gets its own SDL_Window + SDL_Renderer +
 * ImGui context so it can be moved independently.
 * ------------------------------------------------------- */
struct PopOutWindow {
    SDL_Window   *window;
    SDL_Renderer *renderer;
    ImGuiContext  *imguiCtx;
    bool          open;
    int           width;
    int           height;
};

static PopOutWindow s_popSysInfo     = {};
static PopOutWindow s_popNetInfo     = {};
static PopOutWindow s_popGameInfo    = {};
static PopOutWindow s_popSendMsg     = {};
static PopOutWindow s_popPlayers     = {};
static PopOutWindow s_popMapOverview = {};
/* The Scenario Text window (renderScenarioText) takes the owner number one
   past the last script's, so its pop-out, the X's confirm and the native
   menu's rows can name it the way they name a script's panel. */
#define SCN_TEXT_OWNER SCN_PANEL_OWNERS
/* How many scenario windows can be popped out: one per script's panel, and
   the Scenario Text window. */
#define SCN_POP_OWNERS (SCN_PANEL_OWNERS + 1)

/* One per script of the round's list, for that script's scenario panel
   (SCN_PANEL_OWNERS, scenario_panel.h), and one for the Scenario Text
   window at SCN_TEXT_OWNER. A panel's is indexed by the script's position
   on the list, the same owner the panel byte carries. */
static PopOutWindow s_popScnPanel[SCN_POP_OWNERS] = {};

/* Every site that treats the pop-outs as a set — event routing, the
 * focus/mute check, cleanup — walks this table, so adding a pop-out means
 * adding it here and nowhere else. The per-frame pump stays unrolled
 * because each pop-out draws different content. */
static PopOutWindow *const s_popOuts[] = {
    &s_popSysInfo, &s_popNetInfo, &s_popGameInfo, &s_popSendMsg,
    &s_popPlayers, &s_popMapOverview,
    &s_popScnPanel[0], &s_popScnPanel[1], &s_popScnPanel[2],
    &s_popScnPanel[3], &s_popScnPanel[4], &s_popScnPanel[5],
    &s_popScnPanel[6], &s_popScnPanel[7], &s_popScnPanel[8],
    &s_popScnPanel[9], &s_popScnPanel[SCN_TEXT_OWNER]
};
static_assert(SCN_PANEL_OWNERS == 10,
              "s_popOuts lists one scenario panel pop-out per owner");

/* Whether a pop-out is one of the scenario windows', and which owner's:
   a script's panel, or SCN_TEXT_OWNER for the Scenario Text window. */
static int popOutScnPanelOwner(const PopOutWindow *pw) {
    for (int i = 0; i < SCN_POP_OWNERS; i++) {
        if (pw == &s_popScnPanel[i]) return i;
    }
    return -1;
}
#define POPOUT_COUNT ((int)(sizeof(s_popOuts) / sizeof(s_popOuts[0])))

static ImGuiContext *s_mainImguiCtx = nullptr;

/* Map Overview drawing state. An SDL texture only works on the renderer that
   created it, so the shared game atlas (which belongs to the main window's
   renderer) cannot be blitted into the pop-out — the overview gets its own
   sheet on the pop-out's renderer, rebuilt whenever the shared atlas changes
   scale. Both this and the view are torn down in sdl3ImguiCleanup, ahead of
   the renderer they were made on. */
static OverviewView *s_overviewView          = nullptr;
/* What the render reads from the sim, filled under the client mutex and
   drawn from after it is released. Made and torn down with the view. */
static OverviewSnapshot *s_overviewSnapshot  = nullptr;
static SDL_Texture  *s_overviewTiles         = nullptr;
static SDL_Renderer *s_overviewTilesRenderer = nullptr;
static int           s_overviewTilesScale    = 0;
/* The tile-atlas build this sheet came from. A skin change rebuilds the
   atlas without changing the renderer or the scale, so those two alone
   would keep the pop-out on the old art. */
static unsigned int  s_overviewTilesGen      = 0;
/* The padded copy of the moving sprites, off the same sheet and on the same
   renderer, so the pop-out's tanks do not sample the packed layout either
   (sprite_atlas.h). Built and dropped with s_overviewTiles; both NULL leaves
   the sprites drawing from the sheet. */
static SDL_Texture  *s_overviewSprites       = nullptr;
static SpriteAtlas  *s_overviewAtlas         = nullptr;
/* The gunsight sprite, on the pop-out's renderer for the same reason. */
static SDL_Texture  *s_overviewCrosshair         = nullptr;
static SDL_Renderer *s_overviewCrosshairRenderer = nullptr;
/* Last frame's running state, so the start of a game can be told from the
   middle of one — see the auto-hide/reopen in sdl3ImguiPumpAndRender. */
static bool          s_overviewWasRunning    = false;
#ifdef __EMSCRIPTEN__
/* The web has no pop-outs, so the overview is an ImGui window in the main
   context instead, drawn from a view rendered on the main renderer. The size
   is the window's content region as of the last frame, which is what the
   next frame's offscreen render is made at. */
static bool          s_showMapOverviewPanel  = false;
static int           s_mapOverviewPanelW     = 0;
static int           s_mapOverviewPanelH     = 0;
#endif

/* Whether the windows the player drives from (main window + Map Overview)
   held keyboard focus as of the end of the last event poll, and whether any
   focus event arrived during the current one.  Held keys are dropped only
   when that set as a whole gains or loses focus, so handing focus between
   the two windows keeps a key the player is still holding.  Seeded true
   because the main window is created and raised before events start
   flowing, so it owns focus by the time the first one is judged. */
static bool          s_gameInputHadFocus     = true;
static bool          s_focusEventThisPoll    = false;

/* Drops the pop-out's sprite atlas and its texture. Every place that drops
   s_overviewTiles calls this: the atlas is a copy of that sheet. */
static void overviewDropSprites(void) {
    if (s_overviewSprites) {
        SDL_DestroyTexture(s_overviewSprites);
        s_overviewSprites = nullptr;
    }
    tileLoaderFreeSpriteAtlas(s_overviewAtlas);
    s_overviewAtlas = nullptr;
}

static SDL_Texture *overviewEnsureTiles(SDL_Renderer *r) {
    if (!r) return nullptr;

    int want = sdl3DrawGetSheetScale();
    if (want < 1) want = 1;
    unsigned int gen = sdl3DrawGetTilesGeneration();
    /* Records the attempt, not just the result: a build that failed must not
       be retried — and the SVGs re-rasterized — on every frame after. */
    if (s_overviewTilesRenderer == r && s_overviewTilesScale == want &&
        s_overviewTilesGen == gen) {
        return s_overviewTiles;
    }

    if (s_overviewTiles) {
        SDL_DestroyTexture(s_overviewTiles);
        s_overviewTiles = nullptr;
    }
    overviewDropSprites();
    s_overviewTilesRenderer = r;
    s_overviewTilesScale    = want;
    s_overviewTilesGen      = gen;

    SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * want);
    if (!sheet) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "[Overview] tileLoaderBuildSheet failed");
        return nullptr;
    }
    s_overviewTiles = SDL_CreateTextureFromSurface(r, sheet);

    /* The padded copy, before the sheet goes. Not fatal when it fails: the
       sprites keep drawing from the sheet. The sampler is re-asserted every
       frame by overviewViewRenderOffscreen, like the sheet's. */
    s_overviewAtlas = tileLoaderBuildSpriteAtlas(sheet, want);
    if (s_overviewAtlas != nullptr) {
        s_overviewSprites =
            SDL_CreateTextureFromSurface(r, s_overviewAtlas->surface);
        tileLoaderSpriteAtlasDropSurface(s_overviewAtlas);
        if (s_overviewSprites != nullptr) {
            SDL_SetTextureBlendMode(s_overviewSprites, SDL_BLENDMODE_BLEND);
        } else {
            WB_LOG_WARN(WB_LOG_CAT_ASSET,
                        "[Overview] the sprite atlas would not become a "
                        "texture (%s); sprites keep drawing from the sheet",
                        SDL_GetError());
            tileLoaderFreeSpriteAtlas(s_overviewAtlas);
            s_overviewAtlas = nullptr;
        }
    }
    SDL_DestroySurface(sheet);
    if (!s_overviewTiles) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "[Overview] SDL_CreateTextureFromSurface failed: %s",
                     SDL_GetError());
        overviewDropSprites();
        return nullptr;
    }

    /* Blend mode sticks; the sampler does not. The ImGui SDL3 backend sets the
       scale mode per draw, so anything set here is gone by the time the sheet
       is drawn — overviewViewRenderOffscreen re-asserts the player's Texture
       Filter setting on it every frame instead. */
    SDL_SetTextureBlendMode(s_overviewTiles, SDL_BLENDMODE_BLEND);
    return s_overviewTiles;
}

/* The pop-out's own crosshair. Keyed on the renderer alone — the PNG has one
   size, so there is nothing here matching the tile sheet's scale. Like the
   sheet, the attempt is recorded before it is made so a failed load is not
   retried every frame. */
static SDL_Texture *overviewEnsureCrosshair(SDL_Renderer *r) {
    if (!r) return nullptr;

    if (s_overviewCrosshairRenderer == r) {
        return s_overviewCrosshair;
    }

    if (s_overviewCrosshair) {
        SDL_DestroyTexture(s_overviewCrosshair);
        s_overviewCrosshair = nullptr;
    }
    s_overviewCrosshairRenderer = r;

    s_overviewCrosshair = sdl3DrawCreateCrosshairTexture(r);
    if (!s_overviewCrosshair) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "[Overview] sdl3DrawCreateCrosshairTexture failed");
    }
    return s_overviewCrosshair;
}

/* A pop-out's renderer is the same kind as the game window's. When the game
 * window has SDL's GPU 2D renderer, the pop-out gets one too, on the same GPU
 * device: one device can present to several windows, and the process then
 * has a single graphics API and device rather than a second one beside it.
 * When the game window has the default renderer (WINBOLO_GPU_RENDERER=0, or
 * no GPU device could be made), so does the pop-out, and so does a pop-out
 * whose GPU renderer could not be made, which is logged the first time.
 *
 * Textures still belong to the one renderer that made them, so each pop-out
 * keeps loading its own copies. The device belongs to the game window's
 * renderer, which destroys it, so every pop-out renderer must be destroyed
 * first: sdl3DrawCleanup calls sdl3ImguiDestroyPopOuts before it destroys
 * that renderer, and a pop-out is otherwise only hidden. */
static SDL_Renderer *popOutCreateRenderer(SDL_Window *window) {
    SDL_GPUDevice *device = sdl3DrawGetGpuDevice();
    if (device != nullptr) {
        SDL_Renderer *renderer = SDL_CreateGPURenderer(device, window);
        if (renderer != nullptr) return renderer;
        static bool warned = false;
        if (!warned) {
            warned = true;
            WB_LOG_WARN(WB_LOG_CAT_GUI,
                        "[PopOut] no GPU renderer on the game window's device "
                        "(%s); this pop-out uses the default renderer",
                        SDL_GetError());
        }
    }
    return SDL_CreateRenderer(window, NULL);
}

static bool popOutCreate(PopOutWindow *pw, const char *title, int w, int h, Uint32 flags) {
    /* Re-show an existing pop-out rather than recreating it. We deliberately
     * keep the SDL_Window + Metal SDL_Renderer alive across closes and across
     * games: destroying a Metal renderer mid-run releases Metal objects that
     * the Steam overlay (gameoverlayrenderer.dylib) has cached, and the overlay
     * then messages the freed object on the next present of the main window
     * -> SIGSEGV. The renderers are only torn down for real at process exit
     * (sdl3ImguiDestroyPopOuts); the end of a game hides them
     * (sdl3ImguiCleanup). The window may be from an earlier game, so the title
     * is set again in case the language changed since. */
    if (pw->window) {
        pw->open = true;
        SDL_SetWindowTitle(pw->window, title);
        SDL_ShowWindow(pw->window);
        SDL_RaiseWindow(pw->window);
        return true;
    }

    pw->window = SDL_CreateWindow(title, w, h, flags);
    if (!pw->window) return false;

#ifdef _WIN32
    /* Remove minimize/maximize buttons — leave only the close box. A
     * resizable pop-out keeps both: the maximize box is the normal way to
     * fill the screen with it, and stripping it would leave edge-dragging as
     * the only way to make the window bigger. */
    if ((flags & SDL_WINDOW_RESIZABLE) == 0) {
        HWND hwnd = (HWND)SDL_GetPointerProperty(
            SDL_GetWindowProperties(pw->window),
            SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
        if (hwnd) {
            LONG style = GetWindowLong(hwnd, GWL_STYLE);
            style &= ~(WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
            SetWindowLong(hwnd, GWL_STYLE, style);
        }
    }
#endif

    pw->renderer = popOutCreateRenderer(pw->window);
    if (!pw->renderer) {
        SDL_DestroyWindow(pw->window);
        pw->window = NULL;
        return false;
    }
    WB_LOG_INFO(WB_LOG_CAT_GUI, "[PopOut] \"%s\" on the %s renderer", title,
                SDL_GetRendererName(pw->renderer));

    pw->imguiCtx = ImGui::CreateContext();
    ImGui::SetCurrentContext(pw->imguiCtx);
    imguiRegisterPlatformOpenUrl();

    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();
    imguiLoadBoloFont(18.0f * dialogDeckFontMul());
    ImGui_ImplSDL3_InitForSDLRenderer(pw->window, pw->renderer);
    ImGui_ImplSDLRenderer3_Init(pw->renderer);

    pw->open   = true;
    pw->width  = w;
    pw->height = h;

    ImGui::SetCurrentContext(s_mainImguiCtx);
    return true;
}

static void popOutDestroy(PopOutWindow *pw) {
    if (!pw->window) return;

    ImGuiContext *savedCtx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(pw->imguiCtx);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext(pw->imguiCtx);
    ImGui::SetCurrentContext(savedCtx);

    SDL_DestroyRenderer(pw->renderer);
    SDL_DestroyWindow(pw->window);
    *pw = {};
}

/* Runtime "close": hide the window and stop rendering it, but keep the
 * SDL_Renderer + ImGui context alive. See popOutCreate for why we must not
 * call SDL_DestroyRenderer while the app (and the Steam overlay) keeps
 * presenting the main window. */
static void popOutHideEx(PopOutWindow *pw, bool raiseMain) {
    if (!pw->window || !pw->open) return;
    pw->open = false;
    /* A pop-out the player took full screen owns a macOS Space of its own,
     * and hiding it there leaves that Space behind with nothing in it — the
     * raise below then carries focus off to wherever the main window is,
     * across an empty screen. Drop back to windowed first, and wait for it:
     * the raise would otherwise race the transition. */
    if (SDL_GetWindowFlags(pw->window) & SDL_WINDOW_FULLSCREEN) {
        SDL_SetWindowFullscreen(pw->window, false);
        SDL_SyncWindow(pw->window);
    }
    SDL_HideWindow(pw->window);
    if (popOutScnPanelOwner(pw) >= 0) {
        WB_LOG_INFO(WB_LOG_CAT_GUI,
                    "[ScnPanel] owner %d pop-out hidden; flags now 0x%llx raiseMain=%d",
                    popOutScnPanelOwner(pw),
                    (unsigned long long)SDL_GetWindowFlags(pw->window),
                    raiseMain ? 1 : 0);
    }
    /* Hiding the pop-out leaves keyboard focus orphaned (notably on macOS,
     * where the OS does not auto-return key status to the main window), so
     * explicitly raise the main game window back to the front/focus. */
    if (raiseMain && s_window) SDL_RaiseWindow(s_window);
}

static void popOutHide(PopOutWindow *pw) { popOutHideEx(pw, true); }

/* A hide the player did not ask for: a scenario panel's pop-out put away
 * at round end, on disconnect, or because its script's list went. The
 * player may be in another program by then, so the game window is not
 * raised over it. The one exception is a pop-out that holds keyboard
 * focus, which the raise is there to hand back; a scenario pop-out is
 * made not focusable, so that should never happen. */
static void popOutHideQuiet(PopOutWindow *pw) {
    if (!pw->window || !pw->open) return;
    popOutHideEx(pw, SDL_GetKeyboardFocus() == pw->window);
}

/* The window states whose size and position belong to the window manager:
 * full screen, zoomed and minimised. None is geometry the player chose (a
 * minimised window on Windows sits at -32000,-32000), so none is
 * remembered, and none is moved by the lost-window rescue. */
#define POPOUT_OS_MANAGED_FLAGS \
    (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)

/* True while the window manager owns the pop-out's size and position. */
static bool popOutGeometryIsOsManaged(const PopOutWindow *pw) {
    if (!pw->window) return false;
    return (SDL_GetWindowFlags(pw->window) & POPOUT_OS_MANAGED_FLAGS) != 0;
}

/* True when at least one pop-out window is open, shown and not minimised.
 * Every pop-out is in s_popOuts: the five panels, the map overview, each
 * script's scenario panel and the Scenario Text window. `open` says the
 * player or the game has the pop-out up; the window's own flags say whether
 * the OS is showing it, since a pop-out can be minimised on its own and a
 * scenario pop-out is created hidden and shown a moment later.
 *
 * The desktop game loop asks this while the game window is minimised. The
 * pop-outs are drawn and presented from inside sdl3ImguiPumpAndRender, so
 * the loop has to keep drawing frames while one can be seen. Always false
 * where there are no pop-outs (the web, iOS, Android): none is ever opened. */
bool sdl3ImguiAnyPopoutVisible(void) {
    for (PopOutWindow *pw : s_popOuts) {
        if (!pw->open || !pw->window) continue;
        if ((SDL_GetWindowFlags(pw->window) &
             (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) == 0) {
            return true;
        }
    }
    return false;
}

/* Whether a remembered overview rect can still be handed back. A rect saved
 * from before the full screen guard in the resize handler is the display's
 * own — as big as the display, at its origin, which on macOS is up under the
 * menu bar — and handing that back strands the window with no title bar to
 * grab and no close box to click. Both halves of that shape are what is
 * tested, against the usable area rather than the full display: the part
 * clear of the menu bar and the dock. A window the player has dragged
 * part-way off the right or bottom edge is their own doing and is still
 * remembered. A prefs file already carrying a bad rect recovers here. */
static bool overviewSavedGeometryUsable(int x, int y, int w, int h) {
    SDL_Point pt = { x, y };
    SDL_DisplayID disp = SDL_GetDisplayForPoint(&pt);
    if (!disp) return false;
    SDL_Rect usable;
    if (!SDL_GetDisplayUsableBounds(disp, &usable)) return false;
    if (w > usable.w || h > usable.h) return false;
    return x >= usable.x && y >= usable.y;
}

/* The lost-window check shared by the map overview and the scenario panel
 * pop-outs. A window counts as found when enough of its top strip, where
 * the title bar is, sits on the usable area of some display
 * (scnPanelRescueRect has the rule). A lost one is moved onto the primary
 * display's usable area, centred, and cut down to fit it.
 *
 * Run when a pop-out opens and on every display added, removed or moved. A
 * window the OS owns the geometry of (full screen, maximised or minimised)
 * is left alone, and so is everything when SDL reports no displays. The
 * displays handed to the rule are their usable bounds, falling back to the
 * full bounds only when SDL has no usable bounds for one.
 *
 * The rect checked includes the window's frame, so a window whose client
 * area is on screen but whose title bar is under the top of the display or
 * the menu bar still counts as lost. Returns true when it moved the window. */
#define POPOUT_RESCUE_DISPLAYS_MAX 16
static bool popOutRescueWindow(SDL_Window *w) {
    if (w == nullptr) return false;
    if (SDL_GetWindowFlags(w) & POPOUT_OS_MANAGED_FLAGS) {
        return false;
    }

    int count = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&count);
    if (ids == nullptr) return false;
    ScnPanelRect displays[POPOUT_RESCUE_DISPLAYS_MAX];
    int n = 0;
    for (int i = 0; i < count && n < POPOUT_RESCUE_DISPLAYS_MAX; i++) {
        SDL_Rect b;
        if (SDL_GetDisplayUsableBounds(ids[i], &b) ||
            SDL_GetDisplayBounds(ids[i], &b)) {
            displays[n].x = b.x;
            displays[n].y = b.y;
            displays[n].w = b.w;
            displays[n].h = b.h;
            n++;
        }
    }
    SDL_free(ids);

    SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    SDL_Rect pu;
    if (primary == 0 ||
        (!SDL_GetDisplayUsableBounds(primary, &pu) &&
         !SDL_GetDisplayBounds(primary, &pu))) {
        return false;
    }
    const ScnPanelRect primaryUsable = { pu.x, pu.y, pu.w, pu.h };

    int x = 0, y = 0, cw = 0, ch = 0;
    SDL_GetWindowPosition(w, &x, &y);
    SDL_GetWindowSize(w, &cw, &ch);
    /* The frame is unknown until a window has been shown once on some
       platforms; it then reads 0 and the client rect is checked alone. */
    int top = 0, left = 0, bottom = 0, right = 0;
    if (!SDL_GetWindowBordersSize(w, &top, &left, &bottom, &right)) {
        top = left = bottom = right = 0;
    }
    const ScnPanelRect win = { x - left, y - top, cw + left + right,
                               ch + top + bottom };
    ScnPanelRect out;
    if (!scnPanelRescueRect(&win, displays, n, &primaryUsable, &out)) {
        return false;
    }

    int nw = out.w - left - right;
    int nh = out.h - top - bottom;
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    if (nw != cw || nh != ch) SDL_SetWindowSize(w, nw, nh);
    SDL_SetWindowPosition(w, out.x + left, out.y + top);
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "[PopOut] window at %d,%d %dx%d was off every display; moved to %d,%d",
                x, y, cw, ch, out.x + left, out.y + top);
    return true;
}

static bool popOutBeginFrame(PopOutWindow *pw) {
    if (!pw->open || !pw->window) return false;

    /* Everything drawn from here to popOutEndFrame goes to this renderer, so
     * the icon loaders and the flag cache use its slot rather than the game
     * window's. */
    s_popOutRenderer = pw->renderer;

    ImGui::SetCurrentContext(pw->imguiCtx);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    return true;
}

static void popOutBeginContent(void) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("##content", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoDocking);
}

static void popOutEndContent(PopOutWindow *pw) {
    ImGui::End();
}

/* The pop-out whose next frame WINBOLO_DEBUG_POPOUTS wants a picture of
   (debugPopOutsStep), and the file it goes to. */
static PopOutWindow *s_debugPopOutShot = nullptr;
static char s_debugPopOutShotPath[FILENAME_MAX];

/* Writes the pop-out's frame, drawn but not yet presented, to the file
   debugPopOutsStep named. */
static void popOutDebugShot(PopOutWindow *pw) {
    SDL_Surface *shot = SDL_RenderReadPixels(pw->renderer, NULL);
    if (shot != nullptr && SDL_SaveBMP(shot, s_debugPopOutShotPath)) {
        fprintf(stderr, "debug popouts: wrote %s (%s renderer)\n",
                s_debugPopOutShotPath, SDL_GetRendererName(pw->renderer));
    } else {
        fprintf(stderr, "debug popouts: %s not written: %s\n",
                s_debugPopOutShotPath, SDL_GetError());
    }
    SDL_DestroySurface(shot);
    s_debugPopOutShot = nullptr;
}

static void popOutEndFrame(PopOutWindow *pw) {
    dialogDrawNavOutline();
    ImGui::EndFrame();
    dialogDrawNavOutline();
    ImGui::Render();
    SDL_SetRenderDrawColor(pw->renderer, 30, 30, 30, 255);
    SDL_RenderClear(pw->renderer);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), pw->renderer);
    if (s_debugPopOutShot == pw) popOutDebugShot(pw);
    /* Timed as the wait on the graphics card, as the game window's present
       is, not as drawing (client_frontend_cpu.h). */
    clientFrontCpuWaitBegin();
    SDL_RenderPresent(pw->renderer);
    clientFrontCpuWaitEnd(false);
    s_popOutRenderer = nullptr;
}

static void togglePopOut(PopOutWindow *pw, const char *title, int w, int h, Uint32 flags) {
    if (pw->open) {
        popOutHide(pw);
    } else {
        popOutCreate(pw, title, w, h, flags);
    }
}

/* Whether the server is withholding the map overview and the full screen
 * map, as last seen from the connected server and refreshed once a frame in
 * sdl3ImguiPumpAndRender. A file static rather than a ClientSim read at each
 * site because the suppression points below are reached from callers that
 * have no ClientSim in hand. Spectators are exempt: they are on the delayed
 * god-view stream and are not competing.
 *
 * Two things turn it on. The overview window set to None says so directly,
 * which is what a current server sends. Classic mode is read as well,
 * because a server built before None existed answers classic mode with the
 * Classic window and would otherwise hand the overview straight back. */
static bool s_noOverview = false;

static bool overviewSuppressed(void) { return s_noOverview; }

/* Whether the 3D view is up in the running game (s_view3dApplied). Where the
 * server withholds the overview the 3D view is still offered, kept to the
 * classic view's squares (sdl3DrawIsScene3dWindowed), and while it is up the
 * full screen key moves it between the classic window and the full screen
 * layout as it does anywhere else: the full screen map itself stays
 * withheld. */
static bool view3dIsApplied(void);
#if !defined(WINBOLO_SCENE3D)
/* Without the desktop's 3D view nothing here puts it up. */
static bool view3dIsApplied(void) { return false; }
#endif

/* The overview is the one pop-out whose geometry is remembered, so every
 * place that opens it comes through here rather than calling popOutCreate
 * with a fixed size. A saved size below 200 px is treated as junk and
 * replaced by the default — the window would be too small to read a map in.
 *
 * The window is created hidden so a restored position can be applied before
 * it is ever shown; without that it would appear at the OS default and jump.
 * That only applies to the first create: popOutCreate's re-show path keeps
 * the window the player last dragged, position included.
 *
 * The saved position is honoured only while SDL still finds a display under
 * it, so a monitor that has been unplugged since the last run cannot strand
 * the window off-screen. Same test the main window does in winbolo.c. */
static void mapOverviewOpen(void) {
#ifdef __EMSCRIPTEN__
    /* The window inside the canvas. The app flag means browser full screen
       here, which the full screen map never follows, so the test is the map
       mode itself: a game never starts in it on the web, so the game-start
       reopen cannot run ahead of it. */
    if (sdl3DrawIsOverviewInWindow() || overviewSuppressed()) return;
    s_showMapOverviewPanel   = true;
    gameFrontShowMapOverview = true;
    /* The map is coming back on screen, so it says what camera it kept. A
       view not made yet says so on its own when it is. */
    overviewViewShowCameraNotice(s_overviewView);
#else
    /* Full screen mode owns the whole window and draws the same map itself,
       so the pop-out never opens while it is on — in a game, in the lobby or
       in the menus. The test is the app flag rather than the in-window view
       because the view only comes up once a game is running, and the
       game-start reopen runs ahead of it. gameFrontShowMapOverview is left
       alone: a player who had the pop-out flagged to reopen gets it back the
       moment they are back in classic mode. */
    if (gameFrontFullScreen) return;
    /* The server is not offering the overview, so the pop-out does not
       open while that lasts. gameFrontShowMapOverview is
       left alone for the same reason as above: it is the player's own
       preference and it hands the pop-out back on the next server. */
    if (overviewSuppressed()) return;
    bool firstCreate = (s_popMapOverview.window == nullptr);
    int w = gameFrontOverviewW;
    int h = gameFrontOverviewH;
    if (w < 200) w = 640;
    if (h < 200) h = 640;
    /* Only a remembered rect is checked: with no position saved there is
       nothing to check it against, and the size alone cannot strand the
       window. */
    bool havePos = (gameFrontOverviewX >= 0 && gameFrontOverviewY >= 0);
    if (havePos && !overviewSavedGeometryUsable(gameFrontOverviewX,
                                                gameFrontOverviewY, w, h)) {
        w = 640;
        h = 640;
        havePos = false;
    }
    Uint32 flags = SDL_WINDOW_RESIZABLE |
                   (firstCreate ? SDL_WINDOW_HIDDEN : 0);
    if (!popOutCreate(&s_popMapOverview,
                      langGetText(STR_MENU_MAP_OVERVIEW), w, h, flags))
        return;
    if (firstCreate) {
        if (havePos) {
            SDL_SetWindowPosition(s_popMapOverview.window,
                                  gameFrontOverviewX, gameFrontOverviewY);
        }
        SDL_ShowWindow(s_popMapOverview.window);
        SDL_RaiseWindow(s_popMapOverview.window);
    }
    /* The check above only asks whether the saved top-left corner is on a
       display. This one also catches a window whose title bar is off the
       top, and a re-shown window whose display has gone since it was last
       up. Its move is saved by the WINDOW_MOVED handler. */
    popOutRescueWindow(s_popMapOverview.window);
    gameFrontShowMapOverview = true;
    /* The map is coming back on screen, so it says what camera it kept. A
       view not made yet says so on its own when it is. */
    overviewViewShowCameraNotice(s_overviewView);
#endif
}

/* Every path that takes the overview off screen comes through here, so the
 * pointer the view may have switched to the game crosshair is always handed
 * back. overviewViewHandleInput only restores it when the pointer leaves the
 * map, which never happens when the window goes away underneath it. */
static void mapOverviewHide(void) {
#ifdef __EMSCRIPTEN__
    s_showMapOverviewPanel = false;
#else
    if (s_popMapOverview.open) popOutHide(&s_popMapOverview);
#endif
    overviewViewReleaseCursor(s_overviewView);
}

/* An explicit close: the window goes away and is not brought back with the
 * next game. The auto-hide at the end of a game deliberately does not come
 * through here — see the comment there. */
static void mapOverviewClose(void) {
    mapOverviewHide();
    gameFrontShowMapOverview = false;
}

/* True when the in-window overview must leave the main window's size and the
 * app full screen flag alone and switch the view only: a window the page sizes
 * (the web canvas), where the flag means browser full screen, and iOS, where
 * the window always fills the screen and the mode is only ever the player's
 * own request. */
static bool overviewLeavesWindowAlone(SDL_Window *win) {
#if BOLO_MOBILE
    (void)win;
    return true;
#else
    return win && (SDL_GetWindowFlags(win) & SDL_WINDOW_FILL_DOCUMENT);
#endif
}

/* True in the iOS touch layout, the one place the app full screen flag is the
 * player's Full Screen choice for the in-window map: with it on, a game opens
 * with the map up and the map fills the screen, with the touch controls over
 * it (sdl3DrawIsTabletMapFullScreen), rather than the game view's square. The
 * map button still opens and closes the map either way and leaves the choice
 * alone. */
static bool tabletFullScreenOffered(void) {
#if BOLO_MOBILE
    return uiModeIsTablet();
#else
    return false;
#endif
}

/* True where the app full screen flag is the player's full screen map choice,
 * which the map toggle records and a game opens with: the desktop, where it
 * also takes the window full screen, and the iPad's classic screen, whose
 * window always fills the screen. Not on the web canvas, where the flag means
 * the browser's full screen, nor in iOS's touch layout, where the choice is
 * Settings' alone and the map button leaves it as it is
 * (tabletFullScreenOffered). */
static bool fullScreenFlagIsMapChoice(SDL_Window *win) {
#if BOLO_MOBILE
    (void)win;
    return !uiModeIsTablet();
#else
    return !overviewLeavesWindowAlone(win);
#endif
}

/* What a full screen request does right now (fullscreen_key.h): the map, the
 * window, or nothing. Shared by Alt+Enter, the macOS Window menu and the
 * in-game Settings tick, so all three follow one rule. */
static FullScreenKeyAction fullScreenActionNow(ClientSim *cs) {
    /* On the web the 3D view goes with the frame: in the classic view's
       place while the frame is down and in the map's place while it is up
       (src/wasm/web3d.c), so the key switches between the two with the 3D
       view on as it does with it off. */
#if BOLO_MOBILE
    const bool windowOwnsFlag = false;
#else
    const bool windowOwnsFlag = !uiModeIsTablet() && !uiModeIsSteamDeck() &&
                                !overviewLeavesWindowAlone(s_window);
#endif
    return fullScreenKeyAction(cs != nullptr && clientSimIsRunning(cs),
                               overviewSuppressed() && !view3dIsApplied(),
                               windowOwnsFlag);
}

/* Turn the in-window overview on or off. The mode takes the main window
 * fullscreen so the map gets the whole screen; leaving drops the window back
 * to windowed only when the app full screen flag is off, because with it on
 * the window stays full screen for the lobby and the menus. The window call
 * sits outside the mode test on purpose: a flag change with no mode change
 * still has to be able to move the window. A window the page sizes (the web
 * canvas) is left alone: there the mode switches the view only, and the
 * browser's full screen stays the player's own F11. */
static void overviewInWindowSet(bool on) {
    SDL_Window *win = sdl3DrawGetWindow();
    if (on && !win) return;
    /* The 3D view in the full screen layout is drawn by the same in-window
       frame, so while it is up the frame stays on whatever the map is told;
       in the classic window it needs no frame. */
    bool frameOn = on || (sdl3DrawIsScene3d() && !sdl3DrawIsScene3dInClassic());
    if (frameOn != sdl3DrawIsOverviewInWindow()) {
        sdl3DrawSetOverviewInWindow(frameOn);  /* hands the OS pointer back on the way out */
    }
    if (win && !overviewLeavesWindowAlone(win)) {
        SDL_SetWindowFullscreen(win, on || gameFrontFullScreen);
        /* SDL_SetWindowFullscreen is asynchronous on Wayland and X11 and the
           frame that follows reads the window geometry, so wait for the
           transition here — the same reason windowFullScreenChoose syncs. */
        SDL_SyncWindow(win);
    }
}

/* Swaps the pop-out windows and their in-window forms when the in-window
 * frame comes up or goes away, whichever of the full screen map and the 3D
 * view brought it. */
static void overviewInWindowSwapForms(bool on) {
    /* The two views of the map never share the screen, so the pop-out swaps
       with the mode. Going full screen puts it away without forgetting it;
       coming back to classic mode hands it straight back at the size and
       place it was left — the window it had, or a fresh one at the saved
       geometry when this run never opened it. Only in a game: outside one
       the pop-out is already down and gameFrontShowMapOverview is what the
       next game reads. */
#if BOLO_MOBILE
    const bool hasPopOut = false;  /* iOS has no pop-out to hand back */
#else
    const bool hasPopOut = true;
#endif
    if (on) mapOverviewHide();
    else if (hasPopOut && gameFrontShowMapOverview && s_overviewWasRunning) mapOverviewOpen();
    /* The other five — Send Message, Players, and the three Session Info
     * panels — each have TWO forms, and which one is real depends on the mode
     * this call just changed. In classic mode each is a pop-out, a separate OS
     * window; while the overview owns the window each is drawn in-window
     * instead, because a pop-out would land behind a map that is now full
     * screen. Nothing was closing the form the player is leaving behind, and
     * the two forms do not coexist — each panel refuses to draw in-window
     * while its own pop-out is open (renderSendMsgPanel and its four
     * siblings).
     *
     * So a pop-out opened in classic mode and still open at the switch left
     * the panel unable to draw AND the pop-out unreachable behind the full
     * screen window: Send Message could not be brought back by the shortcut or
     * by Players > Send Message, and neither could the other four. The
     * mirror leaves an in-window panel drawn over the classic view that the
     * menu reports as closed, since there it reads the pop-out's flag.
     *
     * Closing the outgoing form settles both. The panel belongs to the mode it
     * was opened in and does not follow the player across; asking for it again
     * in the new mode opens the form that mode actually uses. The map overview
     * above is the one that DOES follow, because it is the mode. */
    if (on) {
        if (s_popSysInfo.open)  popOutHide(&s_popSysInfo);
        if (s_popNetInfo.open)  popOutHide(&s_popNetInfo);
        if (s_popGameInfo.open) popOutHide(&s_popGameInfo);
        if (s_popSendMsg.open)  popOutHide(&s_popSendMsg);
        if (s_popPlayers.open)  popOutHide(&s_popPlayers);
    } else {
        s_showSysInfo      = false;
        s_showNetInfo      = false;
        s_showGameInfo     = false;
        s_showSendMsg      = false;
        s_showPlayersPanel = false;
    }
}

#if defined(WINBOLO_SCENE3D)
static void view3dLayoutAfterFullScreen(bool full);
#endif

/* The player asking for the mode, on or off, which is what the next game
 * brings back. The auto-exit at the end of a game and the teardown in
 * sdl3ImguiCleanup call overviewInWindowSet directly instead: an automatic
 * exit must not forget that the player wanted the mode. The flag is assigned
 * first because overviewInWindowSet reads it — turning the mode off in game
 * has to clear it before the call or the window never leaves full screen. */
static void overviewInWindowChoose(bool on) {
    /* A server withholding the overview refuses entry only. Leaving still
       has to work, or a player already in the map view when they joined
       would be stuck in it.
       Ahead of the assignment below on purpose: gameFrontFullScreen is the
       player's own preference and must survive such a server. */
    if (on && overviewSuppressed() && !view3dIsApplied()) return;
    SDL_Window *win = sdl3DrawGetWindow();
    const bool flagIsChoice = fullScreenFlagIsMapChoice(win);
    if (flagIsChoice) gameFrontFullScreen = on;
    overviewInWindowSet(on);
#if defined(WINBOLO_SCENE3D)
    /* Under the 3D view the choice moves the view between the full screen
       layout and the classic window. */
    view3dLayoutAfterFullScreen(on);
#endif
    /* Follows the frame, not the request: the 3D view keeps the frame up
       when the map is turned off under it. */
    overviewInWindowSwapForms(sdl3DrawIsOverviewInWindow());
    /* The player's own choice, so it survives the run — the same save
       windowFullScreenChoose makes for the same flag on the screens outside
       a game. The auto-exit and the cleanup path call overviewInWindowSet
       directly and deliberately never reach this. */
    if (flagIsChoice) gameFrontSaveCurrentPrefs();
}

/* True while the info panels and Send Message are drawn in the main window
 * *as stand-ins for their pop-outs*: the overview owns the game window, so a
 * separate OS window would land behind the map the player is looking at and
 * each panel opens in-window for the duration.
 *
 * Deliberately narrower than "the panel is in-window". The Settings > Session
 * Info entries open the same in-window panels on every platform and mode, and
 * on the Deck — no menu bar under a controller — that is the only way to
 * reach them; those are the panel's real form, not a stand-in, and the rules
 * keyed on this must leave them exactly as they were. False on the tablet /
 * mobile builds for the same reason: they have no pop-outs at all. The web
 * has no pop-outs either, so with a keyboard and mouse its in-window panels
 * are always in the place of the desktop's pop-outs and take their rules, with
 * or without the full screen map. */
static bool panelsStandInForPopOuts(void) {
#if defined(__EMSCRIPTEN__)
    return !uiModeIsTablet();
#elif !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    return !uiModeIsTablet() && sdl3DrawIsOverviewInWindow();
#else
    return false;
#endif
}

/* True when the panels standing in for pop-outs leave the keyboard with the
 * game. Not with a controller connected: it navigates these panels with the
 * same stick and buttons that drive the tank, so it needs them to hold focus,
 * and the Players panel to suspend the game as it always has. */
static bool panelsShareKeyboard(void) {
    return panelsStandInForPopOuts() && !inputGamepadIsConnected();
}

/* The status column of the frame that fills the window (the full screen map
   and the 3D view), in window pixels, and the ImGui frame it was last laid
   out in: the place the vote and alliance panels take while that frame is
   up. A frame count of -10 is never. */
static struct {
    int   frame;
    float xl, xr, y;
} s_fullFrameAnchor = { -10, 0.0f, 0.0f, 0.0f };

#if defined(__EMSCRIPTEN__)
/* Whether the last frame had the pointer on the web's 3D picture in the
   frame's place, off its panels and under no other window: the picture's
   clicks and square under the pointer are its own there (src/wasm/web3d.c),
   though the frame's window is under the pointer. */
static bool s_webFramePointerOnScene = false;

extern "C" bool sdl3ImguiFramePointerOnScene(void) {
    return s_webFramePointerOnScene;
}
#endif

#if defined(WINBOLO_SCENE3D)
/* -------------------------------------------------------
 * The 3D main view
 * ------------------------------------------------------- */

/* A key switches the view in a game (F3 unless rebound); two more (Page Up
 * and Page Down), or the mouse wheel over the scene, slide the camera
 * between the chase position and straight down. The three are in the key
 * setup dialog. */
#define VIEW3D_LOOK_PER_PIXEL 0.005f /* radians a look round turns for each
                                        pixel the pointer is dragged */
#define VIEW3D_NOTICE_MS      6000
#define VIEW3D_INSET_GRIP     12.0f  /* side of the corner map's resize grip */
#define VIEW3D_INSET_WEDGE    14.0f  /* least length of the camera wedge on it */
#define VIEW3D_INSET_WEDGE_SHARE 0.24f /* and its length as a share of the
                                          map's side */
#define VIEW3D_INSET_WEDGE_ARC 13    /* points along the wedge's far edge */

static bool        s_view3dApplied     = false;
static bool view3dIsApplied(void) { return s_view3dApplied; }
/* The 3D view is up where the server withholds the overview, so its picture
 * is kept to the classic view's squares from straight above
 * (sdl3DrawIsScene3dWindowed): its camera is the window's, and nothing the
 * player does turns, tilts, zooms or moves it. The classic scroll places the
 * window as it does for the classic view. */
static bool view3dKeptToWindow(void) {
    return s_view3dApplied && overviewSuppressed();
}
/* The view is up in the classic window's play field (view3dLayoutSync). */
static bool        s_view3dClassic     = false;
static bool        s_view3dTold        = false;
static Uint64      s_view3dNoticeUntil = 0;
static const char *s_view3dNoticeText  = nullptr;
static Uint64      s_view3dSlideSaveAt = 0;
/* Whether this game has put the camera where the "opens in" setting says. */
static bool        s_view3dOpened      = false;
static bool        s_view3dKeyWasDown  = false;
/* Whether a picture of this game has been drawn. */
static bool        s_view3dGameDrawn   = false;
/* Whether the classic scroll was last told to stand still, and whether a
   game was running at the last frame. */
static bool        s_view3dScrollHeld  = false;
static bool        s_view3dWasRunning  = false;

/* The small classic map in the scene's corner. It has an OverviewView of its
   own, so its zoom and where it looks are its own and the full screen map's
   and the pop-out's are left as they were. It is drawn before the ImGui frame
   is built (view3dInsetRenderOffscreen), from the snapshot the 3D scene was
   drawn from, at the size the last frame placed it at; the frame then puts
   the picture on the scene and takes its wheel, drag and grip. Made on the
   first frame that shows it and dropped with the game. */
static OverviewView *s_view3dInset          = nullptr;
/* The side the last frame placed it at, in pixels, or 0 when it was not
   shown; and whether this frame's picture was drawn. */
static int           s_view3dInsetPx        = 0;
static bool          s_view3dInsetDrawn     = false;
/* The player's tank in this frame's picture, in its pixels, and on the map:
   set only when the map drew the tank. */
static bool          s_view3dInsetTankShown = false;
static float         s_view3dInsetTankSX    = 0.0f;
static float         s_view3dInsetTankSY    = 0.0f;
static float         s_view3dInsetTankMapX  = 0.0f;
static float         s_view3dInsetTankMapY  = 0.0f;
/* The side when a drag of the grip began. */
static float         s_view3dInsetGripFrom  = 0.0f;
/* Its top left corner, from the scene's, when a drag of the map began. */
static float         s_view3dInsetMoveFromX = 0.0f;
static float         s_view3dInsetMoveFromY = 0.0f;

/* The camera the player has moved off the tank, as the full screen map's
   camera stops following when it is panned: the scroll keys move it over the
   map, and it stays where it is put while the tank drives on, until the
   follow key or Home sends it back. It belongs to this game and to this
   showing of the view, and nothing of it is saved. */
static struct {
    bool   free;          /* off the tank, staying where it was put */
    float  x, y;          /* where it looks, in map squares */
    float  heading;       /* the way it faces, held from when it came off */
    bool   returning;     /* on its way back to the tank */
    float  fromX, fromY;  /* where the way back started */
    float  returnT;       /* 0 to 1 along the way back */
    bool   inItemView;    /* an item view had the camera at the last frame */
    bool   freeAfterItem; /* what free goes back to when the item view ends */
    bool   aliveKnown;    /* wasAlive has been read */
    bool   wasAlive;
    /* The bindings read on their edge, as they stood last frame. */
    bool   homeWas, followWas, zoomInWas, zoomOutWas;
    /* The readout of the camera's state (view3dCameraNotice): when it was
       started, 0 for none, and what it shows. */
    Uint64 noticeTick;
    int    noticeKind;
} s_view3dCam;

/* The change to the full screen map that zooming out past the furthest the
   3D camera goes makes, and the change back (scene3d_handover.h). The 3D
   View setting stays on through it: the frame is still the 3D view's, and
   past the change it draws the full screen map, with the map's own zoom,
   look, pointer and keys. It belongs to this game and to this showing of the
   view. */
static struct {
    Scene3dHandover h;
    int  mapRung;          /* the map zoom the change lands on */
    /* The map's camera from before the change, put back when the 3D view
       has the picture again. */
    bool haveMapCamera;
    OverviewCamera mapCamera;
    bool mapHadInput;      /* the map had the pointer at the last frame */
    /* The slide bindings on their edge, as they stood last frame. */
    bool slideUpWas, slideDownWas;
    int  padSlideWas;
} s_view3dMap;

static void view3dMapForget(void);
static void view3dMapFrame(bool shown);

/* The 3D view's photo mode (scene3d_photo.h), below view3dInput. */
static void photoFrame(ClientSim *cs);
static bool photoSceneInput(ClientSim *cs, Scene3dView *view, float rx,
                            float ry, float rw, float rh);
static void photoForget(void);
static const char *photoKeyName(void);
static bool userPauseAllowed(ClientSim *cs);
static bool userGamePaused(void);

static void view3dCameraForget(void) {
    SDL_zero(s_view3dCam);
    /* The scene goes back to following the tank too, so its first picture
       the next time it comes up is not of where this camera was left. */
    Scene3dView *view = sdl3DrawScene3dView();
    if (view != nullptr) {
        scene3dViewSetFocusFirst(view, false);
        scene3dViewClearFocus(view);
        scene3dViewLookKeep(view, false);
    }
}

/* Whether the key bound to a 3D view action is held. An unbound action (0)
 * never is. */
static bool view3dKeyDown(int scancode) {
    int count = 0;
    const bool *state = SDL_GetKeyboardState(&count);
    if (sdl3DrawDebugUiKeyHeld(scancode)) return true;
    return scancode > 0 && scancode < count && state != nullptr && state[scancode];
}

/* The name of the key that switches the view, for the menu. */
static const char *view3dKeyName(void) {
    keyItems keys;
    windowGetKeys(&keys);
    const char *name = keys.kiView3d > 0
                           ? SDL_GetScancodeName((SDL_Scancode)keys.kiView3d) : "";
    return (name != nullptr && name[0] != '\0') ? name : nullptr;
}

static bool view3dOffered(void) {
    return !uiModeIsTablet();
}

static void view3dLatchForget(void);

/* Where the 3D view is drawn: in the classic window's play field, with the
 * classic window's own panels round it, or in the full screen layout. The 3D
 * key opens the view in the layout the player is in and never changes the
 * layout; the full screen key (Alt+Enter) and the View menu's full screen item
 * move between the two with the 3D view staying on, as they move between the
 * classic view and the full screen map in 2D (overviewInWindowChoose). So
 * either layout shows either view. */
static void view3dLayoutSync(bool on, bool classic) {
    classic = on && classic && !uiModeIsTablet();
    if (classic != s_view3dClassic) {
        /* The square held under a resting pointer and the corner map belong
           to the place the scene was drawn in. */
        view3dLatchForget();
        sdl3DrawSetScene3dHoverSquare(-1, -1);
        s_view3dInsetPx = 0;
    }
    s_view3dClassic = classic;
    sdl3DrawSetScene3dInClassic(classic);
    /* Up, the frame is the full screen layout's; down, the full screen map
       stays where the 3D view was in the full screen layout. */
    bool frameOn = on ? !classic : sdl3DrawIsOverviewInWindow() && !overviewSuppressed();
    if (frameOn != sdl3DrawIsOverviewInWindow()) {
        sdl3DrawSetOverviewInWindow(frameOn);
        overviewInWindowSwapForms(frameOn);
    } else if (on && !classic) {
        mapOverviewHide();
    }
}

/* The full screen choice made with the 3D view up: the view moves to the
 * layout chosen. */
static void view3dLayoutAfterFullScreen(bool full) {
    if (s_view3dApplied) view3dLayoutSync(true, !full);
}

/* Puts the 3D view up or takes it down in a running game. */
static void view3dApply(bool on) {
    /* While the scene is still up for a view going down. */
    view3dCameraForget();
    view3dMapForget();
    sdl3DrawSetScene3d(on);
    /* Up, in the layout the player is in now. */
    view3dLayoutSync(on, !sdl3DrawIsOverviewInWindow());
    if (!on) sdl3DrawSetScene3dHoverSquare(-1, -1);
    view3dLatchForget();
    /* The view comes up following the tank, and says so, as the full
       screen map does when it comes up. */
    if (on) s_view3dCam.noticeTick = SDL_GetTicks();
}

/* The end of a game, and teardown: the view goes with the game and the
 * setting stays as the player left it. */
static void view3dGameOver(void) {
    imguiAutoQualityGameClosed();
    photoForget();
    view3dCameraForget();
    view3dMapForget();
    sdl3DrawSetScene3d(false);
    sdl3DrawSetScene3dInClassic(false);
    s_view3dClassic = false;
    s_view3dApplied = false;
    s_view3dOpened  = false;
    s_view3dGameDrawn = false;
    s_view3dWasRunning = false;
    /* The corner map's camera belongs to this game: the next opens on the
       tank, following it, at the saved zoom. Its picture is on the main
       renderer, so it goes before any teardown of that. */
    overviewViewDestroy(s_view3dInset);
    s_view3dInset = nullptr;
    s_view3dInsetPx = 0;
    s_view3dInsetDrawn = false;
    s_view3dInsetTankShown = false;
}

/* The game's picture is drawn before the frame's overlay, and the overlay is
 * where the 3D view is put up: left alone, the first picture of a game would
 * be the classic view's. True while a running game is about to open in the
 * 3D view and has not yet, for the frame loop to leave that picture out. It
 * is true for a game's first two frames at most, so nothing that keeps the
 * view from coming up can leave the game undrawn, and never once a picture
 * of the game has been drawn: the view turned on in the middle of a game
 * follows the classic picture with no black one between. */
bool sdl3ImguiView3dAboutToOpen(struct ClientSim *cs) {
    static int held = 0;
    if (cs == nullptr || !clientSimIsRunning(cs)) {
        s_view3dGameDrawn = false;
        held = 0;
        return false;
    }
    if (s_view3dGameDrawn) return false;
    bool pending = gameFrontView3d && view3dOffered() &&
                   sdl3DrawScene3dAvailable() && !s_view3dApplied;
    if (!pending || held >= 2) {
        s_view3dGameDrawn = true;
        held = 0;
        return false;
    }
    held++;
    return true;
}

static const char *const kView3dNever =
    "The 3D view is not available on this computer.";
static bool s_view3dToldNever = false;

/* The switch key and the menu item. Where the view is available it changes
 * the setting and saves it. Where it is not, it says why and changes nothing:
 * the saved setting decides which renderer the next start makes, and only
 * the Settings dialog changes that. */
/* Whether the switch turned the setting on to start the view's first making
   under the bar, so that a view that turns out not to be drawable here puts
   the setting back as the switch found it. */
static bool s_view3dPrepTurnedOn = false;

static void view3dToggle(void) {
    if (sdl3DrawScene3dPreparing()) {
        if (!sdl3DrawScene3dPrepareUnderBar()) {
            /* While the loading screen is up the switch does nothing: its
               key is held back with the other presses, and this is for the
               ways in that read the key's state or the controller
               directly. */
            SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                         "3D view: the switch pressed while the view is made "
                         "behind the loading screen; nothing done");
            return;
        }
        /* Under the bar the switch takes the 3D view back, or asks for it
           again: the bar follows the setting (view3dPrepareScreen), and the
           preparing goes on either way, so that the next press after it is
           done is instant. */
        gameFrontView3d = !gameFrontView3d;
        gameFrontSaveCurrentPrefs();
        s_view3dPrepTurnedOn = gameFrontView3d;
        sdl3DrawScene3dPrepareWant(gameFrontView3d);
        return;
    }
    /* The time of the press, for the log lines of the view's making after
       it: the first press of a run makes the view and its pipelines. */
    SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                 "3D view: the switch pressed, turning it %s",
                 gameFrontView3d ? "off" : "on");
    /* Turning it off needs no view, so none is made to find out. */
    if (gameFrontView3d && sdl3DrawScene3dMayBeAvailable()) {
        gameFrontView3d = false;
        gameFrontSaveCurrentPrefs();
        return;
    }
    if (sdl3DrawScene3dAvailableOnPress()) {
        gameFrontView3d = !gameFrontView3d;
        gameFrontSaveCurrentPrefs();
        return;
    }
    if (sdl3DrawScene3dPreparing()) {
        /* Asking started the view's first making, under the bar: the
           setting goes on now, and the view comes up once it is made, the
           2D view staying up and playable meanwhile. */
        gameFrontView3d = true;
        gameFrontSaveCurrentPrefs();
        s_view3dPrepTurnedOn = true;
        return;
    }
    s_view3dNoticeText = sdl3DrawScene3dWhyNot() == SDL3DRAW_SCENE3D_NEVER
        ? kView3dNever
        : "Turn the 3D view on in Settings, 3D Renderer, then restart "
          "WinBolo to use it.";
    s_view3dNoticeUntil = SDL_GetTicks() + VIEW3D_NOTICE_MS;
}

/* The same switch on the screens outside a game (view3d_switch.h). */
extern "C" void sdl3ImguiView3dSwitch(void) {
    /* The lobby's replay zoomed out to its 2D picture comes back to its 3D
       one, as zooming in does: the setting stays on. */
    if (lv_view3dHandoverBack()) return;
    view3dToggle();
}

extern "C" bool sdl3ImguiView3dSwitchEvent(const SDL_Event *ev) {
    if (ev == nullptr || !view3dOffered()) return false;
    bool key = false;
    if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat) {
        keyItems keys;
        windowGetKeys(&keys);
        key = keys.kiView3d > 0 && (int)ev->key.scancode == keys.kiView3d;
    }
    bool pad = !key && inputGamepadEventIsView3dToggle(ev);
    if (!key && !pad) return false;
    if (ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput) {
        return false;
    }
    if (imguiKeySetupIsCapturingInGameKey() || imguiKeySetupIsCapturingInGamePad()) {
        return false;
    }
    /* A key still held when a game opens is not a second press there. */
    if (key) s_view3dKeyWasDown = true;
    if (lv_view3dHandoverBack()) return true;
    view3dToggle();
    return true;
}

/* The 3D view's loading screen, over whatever screen is up while the view
 * is made for the first time in a run (sdl3DrawScene3dPreparing): the main
 * menu's logo, "Preparing 3D view..." with the step under way under it, and
 * a bar of how much is done, on a panel over one of the pictures in
 * data/splash filling the window (or the theme's window colour where there
 * is no picture). It goes with a short fade once the view is made. */
#define VIEW3D_PREP_FADE_MS 250
static Uint64 s_view3dPrepFadeFrom = 0;
static float  s_view3dPrepProgress = 0.0f;
static int    s_view3dPrepStep     = 0;

#endif /* WINBOLO_SCENE3D */

/* The preparation's words and colours and its slim bar (view3dPrepBarDraw),
 * drawn by the desktop and by the web client's 3D view alike. */
#if defined(WINBOLO_SCENE3D) || defined(__EMSCRIPTEN__)
static const char *view3dPrepStepText(int step) {
    switch (step) {
    case SCENE3D_PREP_PIPELINES: return langGetText(STR_VIEW3D_PREP_PIPELINES);
    case SCENE3D_PREP_MODELS:    return langGetText(STR_VIEW3D_PREP_MODELS);
    case SCENE3D_PREP_IMAGES:    return langGetText(STR_VIEW3D_PREP_IMAGES);
    case SCENE3D_PREP_GROUND:    return langGetText(STR_VIEW3D_PREP_GROUND);
    default:                     return "";
    }
}

/* A colour of the theme at alpha times its own. */
static ImU32 view3dPrepColour(ImGuiCol which, float alpha) {
    ImVec4 c = ImGui::GetStyle().Colors[which];
    c.w *= alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
}

/* The slim bar itself, on dl, across the top middle of left to right, below
 * top (view3dPrepBarDraw). */
static void view3dPrepBarDrawAt(ImDrawList *dl, float alpha, int step,
                                float progress, float left, float right,
                                float top) {
    ImGuiIO &io = ImGui::GetIO();
    if (io.DisplaySize.x < 1.0f || io.DisplaySize.y < 1.0f) return;
    const float s = dialogComputeScale((int)io.DisplaySize.x,
                                       (int)io.DisplaySize.y);
    ImFont *face = ImGui::GetFont();
    const float font = ImGui::GetFontSize();
    const char *title = langGetText(STR_VIEW3D_PREP_TITLE);
    const char *what = view3dPrepStepText(step);
    const ImVec2 titleExt = face->CalcTextSizeA(font, FLT_MAX, 0.0f, title);
    const ImVec2 whatExt = face->CalcTextSizeA(font, FLT_MAX, 0.0f, what);
    const float pad = SDL_floorf(8.0f * s);
    const float gap = SDL_floorf(14.0f * s);
    const float margin = SDL_floorf(8.0f * s);
    const float barH = SDL_max(3.0f, SDL_floorf(4.0f * s));
    const float lineGap = SDL_floorf(5.0f * s);
    /* As wide as its line needs, at least 280 and at most 520 (at the
       window's scale), and never wider than the clear part of the top. */
    float width = titleExt.x + gap + whatExt.x + pad * 2.0f;
    width = SDL_max(width, 280.0f * s);
    width = SDL_min(width, 520.0f * s);
    width = SDL_min(width, right - left - margin * 2.0f);
    if (width < 40.0f) return;
    width = SDL_ceilf(width);
    /* Where the line does not fit (the Deck's larger text over its narrower
       view), the step goes on a line of its own under the title. */
    const bool twoLines = titleExt.x + gap + whatExt.x + pad * 2.0f > width;
    const float textH = twoLines ? titleExt.y + whatExt.y
                                 : SDL_max(titleExt.y, whatExt.y);
    const float height = pad + textH + lineGap + barH + pad;
    const ImVec2 p0(SDL_floorf((left + right - width) * 0.5f),
                    SDL_floorf(top + margin));
    const ImVec2 p1(p0.x + width, p0.y + height);
    const float round = SDL_floorf(5.0f * s);
    dl->AddRectFilled(p0, p1, view3dPrepColour(ImGuiCol_WindowBg, 0.9f * alpha),
                      round);
    dl->AddRect(p0, p1, view3dPrepColour(ImGuiCol_Border, alpha), round);
    /* The line, clipped to the panel where the window is narrow. */
    dl->PushClipRect(ImVec2(p0.x + pad, p0.y), ImVec2(p1.x - pad, p1.y), true);
    const float y = p0.y + pad;
    dl->AddText(face, font, ImVec2(p0.x + pad, y),
                view3dPrepColour(ImGuiCol_Text, alpha), title);
    const ImVec2 whatAt = twoLines
                              ? ImVec2(p0.x + pad, y + titleExt.y)
                              : ImVec2(p0.x + pad + titleExt.x + gap, y);
    dl->AddText(face, font, whatAt,
                view3dPrepColour(ImGuiCol_Text, 0.62f * alpha), what);
    dl->PopClipRect();
    /* The bar: the theme's frame for the track, its check mark's blue for
       what is done. */
    const ImVec2 b0(p0.x + pad, y + textH + lineGap);
    const ImVec2 b1(p1.x - pad, b0.y + barH);
    const float barRound = barH * 0.5f;
    dl->AddRectFilled(b0, b1, view3dPrepColour(ImGuiCol_FrameBg, alpha),
                      barRound);
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    const float fillW = SDL_floorf((b1.x - b0.x) * progress);
    if (fillW >= 1.0f) {
        dl->AddRectFilled(b0, ImVec2(b0.x + SDL_max(fillW, barH), b1.y),
                          view3dPrepColour(ImGuiCol_CheckMark, alpha),
                          barRound);
    }
}

#if defined(__EMSCRIPTEN__)
/* The same bar over the web client's classic view while its 3D view is
 * prepared (src/wasm/web3d.c), across the top middle of left to right. */
extern "C" void sdl3ImguiView3dPrepBarDraw(void *drawList, float alpha,
                                           int step, float progress,
                                           float left, float right,
                                           float top) {
    if (drawList == nullptr) return;
    view3dPrepBarDrawAt((ImDrawList *)drawList, alpha, step, progress, left,
                        right, top);
}
#endif
#endif /* WINBOLO_SCENE3D || __EMSCRIPTEN__ */

#if defined(WINBOLO_SCENE3D)

static void view3dPrepDraw(float alpha, int step, float progress) {
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 screen = io.DisplaySize;
    if (screen.x < 1.0f || screen.y < 1.0f) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    /* The main menu's sizes: its scale for the window (dialogComputeScale),
       its logo at three quarters of the picture's size times that scale, and
       the screen's own font. */
    const float s = dialogComputeScale((int)screen.x, (int)screen.y);
    const float font = ImGui::GetFontSize();
    const float titleSize = SDL_floorf(font * 1.5f);
    const float stepSize = font;
    ImFont *face = ImGui::GetFont();

    /* The screen under it covered, opaque: by the run's picture, scaled to
       fill the window with what overhangs cut off evenly, or by the theme's
       window colour where there is no picture. */
    ImVec4 back = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    SDL_Texture *splash = sdl3DrawScene3dPrepareSplash();
    float splashW = 0.0f, splashH = 0.0f;
    if (splash != nullptr) SDL_GetTextureSize(splash, &splashW, &splashH);
    const bool pictured = splash != nullptr && splashW >= 1.0f && splashH >= 1.0f;
    if (pictured) {
        float u = 0.0f, v = 0.0f;
        if (splashW * screen.y > splashH * screen.x) {
            u = 0.5f - 0.5f * (splashH * screen.x) / (splashW * screen.y);
        } else {
            v = 0.5f - 0.5f * (splashW * screen.y) / (splashH * screen.x);
        }
        dl->AddImage((ImTextureID)splash, ImVec2(0.0f, 0.0f), screen,
                     ImVec2(u, v), ImVec2(1.0f - u, 1.0f - v),
                     IM_COL32(255, 255, 255, (int)(255.0f * alpha)));
    } else {
        back.w = alpha;
        dl->AddRectFilled(ImVec2(0.0f, 0.0f), screen,
                          ImGui::ColorConvertFloat4ToU32(back));
    }

    SDL_Texture *logo = sdl3DrawScene3dPrepareLogo();
    float logoW = 0.0f, logoH = 0.0f;
    if (logo != nullptr) {
        float nativeW = 0.0f, nativeH = 0.0f;
        SDL_GetTextureSize(logo, &nativeW, &nativeH);
        logoW = nativeW * 0.75f;
        logoH = nativeH * 0.75f;
        if (s > 1.05f) { logoW *= s; logoH *= s; }
        /* Never wider than most of the window, nor taller than a third. */
        float most = screen.x * 0.8f;
        if (logoW > most) { logoH *= most / logoW; logoW = most; }
        most = screen.y * 0.34f;
        if (logoH > most) { logoW *= most / logoH; logoH = most; }
        logoW = SDL_floorf(logoW);
        logoH = SDL_floorf(logoH);
    }

    const char *title = langGetText(STR_VIEW3D_PREP_TITLE);
    const char *what = view3dPrepStepText(step);
    const ImVec2 titleExt = face->CalcTextSizeA(titleSize, FLT_MAX, 0.0f, title);
    const ImVec2 whatExt = face->CalcTextSizeA(stepSize, FLT_MAX, 0.0f, what);
    const float barW = SDL_floorf(SDL_min(screen.x * 0.8f,
                                          SDL_max(logoW, 360.0f * s)));
    const float barH = SDL_max(6.0f, SDL_floorf(8.0f * s));
    const float logoGap = logo != nullptr ? SDL_floorf(28.0f * s) : 0.0f;
    const float lineGap = SDL_floorf(6.0f * s);
    const float barGap = SDL_floorf(18.0f * s);
    const float height = logoH + logoGap + titleExt.y + lineGap + whatExt.y +
                         barGap + barH;
    /* A little above the middle, where the eye goes first. */
    float y = SDL_floorf((screen.y - height) * 0.45f);
    if (y < 0.0f) y = 0.0f;
    const float cx = screen.x * 0.5f;

    if (pictured) {
        /* A panel in the theme's window colour under the logo, the text and
           the bar, so they read over any picture. */
        const float pad = SDL_floorf(24.0f * s);
        const float wide = SDL_max(SDL_max(barW, logoW),
                                   SDL_max(titleExt.x, whatExt.x));
        back.w = 0.82f * alpha;
        dl->AddRectFilled(ImVec2(SDL_floorf(cx - wide * 0.5f) - pad, y - pad),
                          ImVec2(SDL_floorf(cx + wide * 0.5f) + pad,
                                 y + height + pad),
                          ImGui::ColorConvertFloat4ToU32(back),
                          SDL_floorf(10.0f * s));
    }

    if (logo != nullptr) {
        ImVec2 at(SDL_floorf(cx - logoW * 0.5f), y);
        dl->AddImage((ImTextureID)logo, at, ImVec2(at.x + logoW, at.y + logoH),
                     ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                     IM_COL32(255, 255, 255, (int)(255.0f * alpha)));
        y += logoH + logoGap;
    }
    dl->AddText(face, titleSize, ImVec2(SDL_floorf(cx - titleExt.x * 0.5f), y),
                view3dPrepColour(ImGuiCol_Text, alpha), title);
    y += titleExt.y + lineGap;
    dl->AddText(face, stepSize, ImVec2(SDL_floorf(cx - whatExt.x * 0.5f), y),
                view3dPrepColour(ImGuiCol_Text, 0.62f * alpha), what);
    y += whatExt.y + barGap;

    /* The bar: the theme's frame for the track, its check mark's blue for
       what is done. */
    const ImVec2 b0(SDL_floorf(cx - barW * 0.5f), y);
    const ImVec2 b1(b0.x + barW, y + barH);
    const float round = barH * 0.5f;
    dl->AddRectFilled(b0, b1, view3dPrepColour(ImGuiCol_FrameBg, alpha), round);
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    const float fillW = SDL_floorf(barW * progress);
    if (fillW >= 1.0f) {
        dl->AddRectFilled(b0, ImVec2(b0.x + SDL_max(fillW, barH), b1.y),
                          view3dPrepColour(ImGuiCol_CheckMark, alpha), round);
    }
    dl->AddRect(b0, b1, view3dPrepColour(ImGuiCol_Border, alpha), round);
}

/* Where the bar goes: across the top middle of the game's picture, clear of
 * its panels. In the full screen layout that is between the build strip on
 * the left and the status column on the right, along the top; the newswire
 * is along the bottom. In the classic layout it is the top of the main view,
 * beside the status panels. Elsewhere (the menu, the lobby) it is the top of
 * the window, under the menu bar. Left, right and top, in ImGui's
 * coordinates; true in a game. */
static bool view3dPrepBarRegion(float *left, float *right, float *top) {
    ImGuiIO &io = ImGui::GetIO();
    *left = 0.0f;
    *right = io.DisplaySize.x;
    *top = (float)MENU_BAR_HEIGHT;
    if (!s_view3dWasRunning) return false;
    float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
    OverviewHudLayout hud;
    if (sdl3DrawIsOverviewInWindow() &&
        sdl3DrawGetOverviewInWindowRect(&rx, &ry, &rw, &rh) && rw > 1.0f) {
        *left = rx;
        *right = rx + rw;
        *top = ry;
        if (sdl3DrawGetOverviewHudLayout(&hud)) {
            if (hud.buildW > 0.0f) *left = rx + hud.buildX + hud.buildW;
            if (hud.columnW > 0.0f && rx + hud.columnX > *left) {
                *right = rx + hud.columnX;
            }
        }
        return true;
    }
    float gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f, tw = 0.0f, th = 0.0f;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    if (sdl3DrawGetMainViewGameRect(&gx, &gy, &gw, &gh, &tw, &th) &&
        sdl3DrawGameToRenderCoords(gx, gy, &x0, &y0) &&
        sdl3DrawGameToRenderCoords(gx + gw, gy + gh, &x1, &y1) &&
        x1 - x0 > 1.0f) {
        *left = x0;
        *right = x1;
        *top = y0;
    }
    return true;
}

/* The slim bar over the 2D picture while the view is prepared under it: one
 * line with "Preparing the 3D view" and the step under way, and a thin bar of
 * how much is done, on a small panel in the theme's window colour across the
 * top middle (view3dPrepBarRegion). In a game it is drawn under every ImGui
 * window, so the message window, menus, popups and dialogs stay over it.
 * Outside a game the screens (the menu, the lobby, the finder) are windows
 * as large as the window, which would hide it, so it goes over them. It
 * takes no input. */
static void view3dPrepBarDraw(float alpha, int step, float progress) {
    float left = 0.0f, right = 0.0f, top = 0.0f;
    const bool inGame = view3dPrepBarRegion(&left, &right, &top);
    ImDrawList *dl = inGame ? ImGui::GetBackgroundDrawList()
                            : ImGui::GetForegroundDrawList();
    view3dPrepBarDrawAt(dl, alpha, step, progress, left, right, top);
}

/* What was drawn for the preparation in the last frame
   (SCENE3D_PREP_SHOW_*), for the fade after it ends. */
static int s_view3dPrepShown = SCENE3D_PREP_SHOW_NONE;

/* Once a frame, from every screen of the game, last in its ImGui frame: the
 * next slice of the view's first making, then the bar or the loading screen
 * over the frame. Also their fade once the view is made, and the setting put
 * back where the view cannot be drawn after all. Under the bar it follows
 * the setting: taken back however it was (the key, the menu, Settings), the
 * bar goes and the preparing finishes quietly. */
static void view3dPrepareScreen(void) {
    /* Whether the preparation under way is under the bar, kept for its
       failure. */
    static bool underBar = false;
    const bool was = sdl3DrawScene3dPreparing();
    if (was) {
        underBar = sdl3DrawScene3dPrepareUnderBar();
        if (underBar) {
            sdl3DrawScene3dPrepareWant(gameFrontView3d);
        }
        /* Behind the loading screen the slice is small, and the pipelines
           are made on a thread of their own. */
        sdl3DrawScene3dPrepareSlice();
    }
    const bool now = sdl3DrawScene3dPreparing();
    if (sdl3DrawScene3dPrepareTakeFailed()) {
        /* The existing "not available" handling takes over: the switch's
           notice, and the setting as the switch found it. Under the bar a
           press turned it on, whichever way it came (the key, the menu,
           Settings, the Log Viewer or the map editor in the window), so it
           goes off again rather than staying on where it cannot be
           drawn. */
        if ((s_view3dPrepTurnedOn || underBar) && gameFrontView3d) {
            gameFrontView3d = false;
            gameFrontSaveCurrentPrefs();
            s_view3dNoticeText = kView3dNever;
            s_view3dNoticeUntil = SDL_GetTicks() + VIEW3D_NOTICE_MS;
            s_view3dToldNever = true;
        }
        s_view3dPrepTurnedOn = false;
        underBar = false;
        s_view3dPrepFadeFrom = 0;
        s_view3dPrepShown = SCENE3D_PREP_SHOW_NONE;
        return;
    }
    float alpha = 1.0f;
    int show = sdl3DrawScene3dPrepareShow();
    if (now) {
        s_view3dPrepStep = sdl3DrawScene3dPrepareStatus(&s_view3dPrepProgress);
        s_view3dPrepFadeFrom = 0;
        s_view3dPrepShown = show;
        if (show == SCENE3D_PREP_SHOW_NONE) return;
    } else {
        if (was) {
            /* Made: the bar full, then the fade over the first frames of the
               view. Made quietly, after the switch was taken back, nothing
               shows. */
            s_view3dPrepTurnedOn = false;
            underBar = false;
            s_view3dPrepProgress = 1.0f;
            s_view3dPrepFadeFrom =
                s_view3dPrepShown != SCENE3D_PREP_SHOW_NONE ? SDL_GetTicks() : 0;
        }
        if (s_view3dPrepFadeFrom == 0) return;
        Uint64 gone = SDL_GetTicks() - s_view3dPrepFadeFrom;
        if (gone >= VIEW3D_PREP_FADE_MS) {
            s_view3dPrepFadeFrom = 0;
            s_view3dPrepShown = SCENE3D_PREP_SHOW_NONE;
            return;
        }
        alpha = 1.0f - (float)gone / (float)VIEW3D_PREP_FADE_MS;
        show = s_view3dPrepShown;
    }
    if (show == SCENE3D_PREP_SHOW_BAR) {
        view3dPrepBarDraw(alpha, s_view3dPrepStep, s_view3dPrepProgress);
        if (now) sdl3DrawScene3dPrepareShown();
        return;
    }
    if (now) {
        /* The keys and the controller's buttons belong to the screen for the
           next frame, so the navigation of what is under it does not move or
           press anything: the presses are dropped from the event queue, but
           the ImGui backend reads the controller's buttons directly. Taking
           the focus instead would close a popup open under the screen. */
        const ImGuiID owner = ImHashStr("##view3dPrepare");
        for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_Gamepad_END;
             key++) {
            ImGui::SetKeyOwner((ImGuiKey)key, owner);
        }
    }
    view3dPrepDraw(alpha, s_view3dPrepStep, s_view3dPrepProgress);
    if (now) sdl3DrawScene3dPrepareShown();
}

extern "C" void sdl3ImguiView3dSwitchNotice(void) {
    view3dPrepareScreen();
    if (s_view3dNoticeText == nullptr || SDL_GetTicks() >= s_view3dNoticeUntil) {
        return;
    }
    ImGuiIO    &io   = ImGui::GetIO();
    ImDrawList *dl   = ImGui::GetForegroundDrawList();
    ImVec2      size = ImGui::CalcTextSize(s_view3dNoticeText);
    const float pad  = ImGui::GetFontSize() * 0.5f;
    ImVec2      pos(SDL_floorf((io.DisplaySize.x - size.x) * 0.5f),
                    SDL_floorf(ImGui::GetFontSize() + pad));
    dl->AddRectFilled(ImVec2(pos.x - pad, pos.y - pad * 0.6f),
                      ImVec2(pos.x + size.x + pad, pos.y + size.y + pad * 0.6f),
                      IM_COL32(0, 0, 0, 200), 4.0f);
    dl->AddText(pos, IM_COL32(255, 255, 255, 255), s_view3dNoticeText);
}

/* The game's setting and key for the Log Viewer and the map editor when they
 * run in the game's window (view3d_setting.h). They draw the view themselves
 * and have asked whether they can; the setting changes only where the game
 * can draw it too, as with the key in a game. */
extern "C" bool view3dSettingOn(void) {
    return gameFrontView3d;
}

extern "C" void view3dSettingSet(bool on) {
    if (gameFrontView3d == on) return;
    if (on) {
        /* The first ask may start the view's making under the bar: the
           setting goes on, and the view comes up once made. */
        if (!sdl3DrawScene3dAvailableOnPress()) {
            if (!sdl3DrawScene3dPreparing()) return;
            s_view3dPrepTurnedOn = true;
        }
    } else if (!sdl3DrawScene3dMayBeAvailable()) {
        return;
    }
    gameFrontView3d = on;
    gameFrontSaveCurrentPrefs();
    sdl3DrawScene3dPrepareWant(on);
}

extern "C" bool view3dSettingIsSwitchPress(const SDL_Event *ev) {
    if (ev == nullptr || !view3dOffered()) return false;
    if (ev->type == SDL_EVENT_KEY_DOWN) {
        if (ev->key.repeat) return false;
        keyItems keys;
        windowGetKeys(&keys);
        return keys.kiView3d > 0 && (int)ev->key.scancode == keys.kiView3d;
    }
    return inputGamepadEventIsView3dToggle(ev);
}

extern "C" const char *view3dSettingKeyName(void) {
    return view3dKeyName();
}

/* The menu's Save Picture: the scene of the next frame, without the panels,
 * as a PNG in <pref folder>/clips, where the GIFs go. The message that says
 * where comes up when it is written (view3dFrame). */
static char s_view3dPicturePath[1024];
static char s_view3dPictureNote[1100];
static Uint64 s_view3dPictureNoteUntil = 0;

/* Whether a file is there already, for a picture's name. */
static bool view3dPathTaken(const char *path, void *ctx) {
    (void)ctx;
    return SDL_GetPathInfo(path, nullptr);
}

/* A new picture's path in <pref folder>/clips, where the GIFs go: named for
   the moment, with -2, -3 and so on after it for a second picture in the
   same second, and never a file that is there already. The file's name
   alone starts at out + *nameAt. false when there is none to be had. */
static bool view3dPicturePath(char *out, size_t cap, size_t *nameAt) {
    char dir[900];
    char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
    SDL_DateTime dt;
    SDL_Time now = 0;
    SDL_snprintf(dir, sizeof(dir), "%sclips", prefDir != nullptr ? prefDir : "");
    SDL_free(prefDir);
    SDL_CreateDirectory(dir);
    SDL_zero(dt);
    if (SDL_GetCurrentTime(&now)) SDL_TimeToDateTime(now, &dt, true);
    return scene3dPhotoFileName(out, cap, dir, dt.year, dt.month, dt.day,
                                dt.hour, dt.minute, dt.second,
                                view3dPathTaken, nullptr, nameAt);
}

static void view3dSavePicture(void) {
    if (view3dPicturePath(s_view3dPicturePath, sizeof(s_view3dPicturePath),
                          nullptr)) {
        sdl3DrawScene3dRequestPicture(s_view3dPicturePath);
    }
}

static const Scene3dFreeCamRules *view3dRules(void);

/* Under an overview window placed from the classic view, a camera moved off
 * the tank goes no further from it than the classic view's scroll keys take
 * that view: the window of the classic view's size round the square it looks
 * at keeps the whole tank inside it and stays on the map. The window is put
 * there (view3dPlaceWindow), so what the camera looks at is live, as the
 * classic view shows it; and a tank driven to the window's edge pushes the
 * camera along. The tank is at (tankX, tankY). Call with the client locked. */
static void view3dHoldToWindow(ClientSim *cs, float tankX, float tankY) {
    if (!s_view3dCam.free || !clientSimOverviewWindowFollowsView(cs)) return;
    Scene3dFreeCam at = {};
    at.x = s_view3dCam.x;
    at.y = s_view3dCam.y;
    scene3dFreeCamHoldToWindow(&at, view3dRules(), tankX, tankY);
    s_view3dCam.x = at.x;
    s_view3dCam.y = at.y;
}

/* How far ahead of the tank, in squares, the middle of the classic view's
 * window is put while the chase camera is behind the tank. That leaves four
 * live squares behind the tank, which is as far back as the chase camera
 * shows the ground, and keeps the tank clear of the two squares from the
 * window's edge at which the classic scroll takes over. */
#define VIEW3D_WINDOW_LEAD 3.0f

/* Where the classic view's window sits decides which squares are live when
 * the server's overview window is the classic one, and in the 3D view nobody
 * can see that window: left to the classic scroll it trails with the tank two
 * squares from its leading edge, so the camera looks out over remembered
 * ground with no tanks drawn on it. While the 3D view is up the window is
 * put round the tank instead, moved ahead of it by as much as the camera
 * looks ahead: all the way at the chase position, not at all from straight
 * above. A window a square off is left alone so it does not move back and
 * forth as the tank turns. A camera the player has moved off the tank takes
 * the window with it instead (view3dHoldToWindow). */
static void view3dPlaceWindow(ClientSim *cs) {
    float tankX = 0.0f, tankY = 0.0f;
    clientMutexWaitFor();
    if (!clientSimIsInItemView(cs) && clientSimIsMyTankAlive(cs) &&
        clientSimGetMyTankMapPosF(cs, &tankX, &tankY)) {
        int midX = 0, midY = 0;
        /* A camera the player has moved off the tank under a window placed
           from the classic view has the window round the square it looks
           at, as the scroll keys would have put it in the classic view, and
           it goes there exactly. */
        bool onCamera = s_view3dCam.free &&
                        clientSimOverviewWindowFollowsView(cs);
        if (onCamera) {
            view3dHoldToWindow(cs, tankX, tankY);
            Scene3dFreeCam at = {};
            at.x = s_view3dCam.x;
            at.y = s_view3dCam.y;
            scene3dFreeCamWindowSquare(&at, &midX, &midY);
        } else {
            /* With north kept up, or straight down kept, the camera looks
               north whichever way the tank faces, and that is the way the
               window goes. */
            float angle = (gameFrontView3dNorthUp || gameFrontView3dTopDown)
                ? 0.0f
                : (float)clientSimGetTank256Dir(cs) * (6.2831853f / 256.0f);
            float lead  = VIEW3D_WINDOW_LEAD * (1.0f - gameFrontView3dSlide);
            midX = (int)SDL_floorf(tankX + SDL_sinf(angle) * lead);
            midY = (int)SDL_floorf(tankY - SDL_cosf(angle) * lead);
        }
        /* The view's offset is the square before its first column and row,
           and the window is fifteen squares across. */
        int dx = (midX - 8) - (int)clientSimGetXOffset(cs);
        int dy = (midY - 8) - (int)clientSimGetYOffset(cs);
        bool move = onCamera ? (dx != 0 || dy != 0)
                             : (dx > 1 || dx < -1 || dy > 1 || dy < -1);
        if (move) {
            clientSimPanX(cs, dx);
            clientSimPanY(cs, dy);
        }
    }
    clientMutexRelease();
}

/* Where the classic view's window stood when the 3D view came up, to put it
 * back when the 3D view goes. */
static bool s_view3dHaveScroll = false;
static int  s_view3dScrollX = 0, s_view3dScrollY = 0;

static void view3dSaveWindow(ClientSim *cs) {
    clientMutexWaitFor();
    s_view3dScrollX = (int)clientSimGetXOffset(cs);
    s_view3dScrollY = (int)clientSimGetYOffset(cs);
    s_view3dHaveScroll = true;
    clientMutexRelease();
}

/* Puts the classic view's window back where it stood before the 3D view
 * moved it. A tank that has driven on since then is brought two squares
 * inside the window's edge, which is where the classic scroll would have
 * carried the window to as the tank drove. */
static void view3dRestoreWindow(ClientSim *cs) {
    float tankX = 0.0f, tankY = 0.0f;
    if (!s_view3dHaveScroll) return;
    s_view3dHaveScroll = false;
    clientMutexWaitFor();
    if (!clientSimIsInItemView(cs)) {
        int offX = s_view3dScrollX, offY = s_view3dScrollY;
        if (clientSimIsMyTankAlive(cs) &&
            clientSimGetMyTankMapPosF(cs, &tankX, &tankY)) {
            int tx = (int)SDL_floorf(tankX), ty = (int)SDL_floorf(tankY);
            /* The window is the fifteen squares after its offset. */
            if (tx < offX + 3)  offX = tx - 3;
            if (tx > offX + 13) offX = tx - 13;
            if (ty < offY + 3)  offY = ty - 3;
            if (ty > offY + 13) offY = ty - 13;
        }
        int dx = offX - (int)clientSimGetXOffset(cs);
        int dy = offY - (int)clientSimGetYOffset(cs);
        if (dx != 0) clientSimPanX(cs, dx);
        if (dy != 0) clientSimPanY(cs, dy);
    }
    clientMutexRelease();
}

/* Once a frame in a game: the switch key, bringing the view in line with the
 * setting, and the message that says why the view did not come up. The key
 * changes the setting in every state of the game's frame, as it does on the
 * screens outside a game (view3d_switch.h); the view follows it once the game
 * is running. */
static void view3dFrame(ClientSim *cs) {
    bool running = (cs != nullptr && clientSimIsRunning(cs));
    ImGuiIO &io = ImGui::GetIO();
    keyItems keys;
    windowGetKeys(&keys);
    bool keyDown = view3dKeyDown(keys.kiView3d);
    /* The controller's binding is read every frame so a press made outside
       a game is not kept for the next one. */
    bool padPressed = inputGamepadIsView3dToggleEdge();
    if (view3dOffered() && !io.WantTextInput &&
        !imguiKeySetupIsCapturingInGameKey() &&
        ((keyDown && !s_view3dKeyWasDown) || padPressed)) {
        /* Zoomed out to the map, the key brings the 3D view back, as
           zooming in does: the setting is on, and the key is the way to the
           3D picture. */
        if (s_view3dApplied && scene3dHandoverActive(&s_view3dMap.h)) {
            scene3dHandoverTo3d(&s_view3dMap.h);
        } else {
            view3dToggle();
        }
    }
    s_view3dKeyWasDown = keyDown;

    /* The manual hold kept for when the 3D view is left belongs to the game
       it was kept in. A game that ends in the 3D view, and one that starts
       with the scroll still standing from the game before, drops it, so the
       next leaving of the 3D view does not bring back a hold from an earlier
       game. */
    if (running != s_view3dWasRunning) {
        if (s_view3dScrollHeld && cs != nullptr) {
            clientMutexWaitFor();
            clientSimSetScrollSuspended(cs, false);
            clientSimSetAutoScrollOverride(cs, FALSE);
            clientMutexRelease();
            s_view3dScrollHeld = false;
        }
        s_view3dWasRunning = running;
    }

    bool asked = running && gameFrontView3d && view3dOffered();
    const char *why = nullptr;
    bool unavailable = false;
    if (asked && !sdl3DrawScene3dAvailable() && !sdl3DrawScene3dPreparing()) {
        unavailable = sdl3DrawScene3dWhyNot() == SDL3DRAW_SCENE3D_NEVER;
        why = unavailable
                  ? kView3dNever
                  : "The 3D view starts with the next launch of WinBolo. Restart to use it.";
    }
    if (why != nullptr) {
        /* A computer that cannot draw the view is told once, not every game. */
        if (!s_view3dTold && !(unavailable && s_view3dToldNever)) {
            s_view3dNoticeText  = why;
            s_view3dNoticeUntil = SDL_GetTicks() + VIEW3D_NOTICE_MS;
            if (unavailable) s_view3dToldNever = true;
        }
        s_view3dTold = true;
    } else {
        s_view3dTold = false;
        if (asked) s_view3dNoticeUntil = 0;
    }

    /* While the view is made behind the loading screen it comes up once it
       can draw (the screen's last step waits for its ground). */
    bool want = asked && why == nullptr &&
                (!sdl3DrawScene3dPreparing() || sdl3DrawScene3dAvailable());
    if (want && !s_view3dOpened) {
        /* The first 3D frame of a game: the camera goes where the setting
           says a game opens, and stays the player's to move after that. */
        s_view3dOpened = true;
        if (gameFrontView3dOpen == VIEW3D_OPEN_CHASE) {
            gameFrontView3dSlide = 0.0f;
        } else if (gameFrontView3dOpen == VIEW3D_OPEN_TOP_DOWN) {
            gameFrontView3dSlide = 1.0f;
        }
    }
    /* Kept to the classic view's squares, the window is the classic view's
       own and stays the classic scroll's: it is not kept to be put back. */
    const bool kept = want && overviewSuppressed();
    if (want != s_view3dApplied) {
        if (want) {
            if (!kept) view3dSaveWindow(cs);
        } else if (running) {
            view3dRestoreWindow(cs);
        }
        view3dApply(want);
        s_view3dApplied = want;
    }
    if (!running) s_view3dHaveScroll = false;
    /* The classic scroll does not follow the tank while the 3D view places
       the window. Kept to the classic view's squares it places it, as it
       does for the classic view: near the edge it moves the window on, and
       the scroll keys move it. */
    const bool placed = want && !kept;
    if (cs != nullptr) {
        clientMutexWaitFor();
        clientSimSetScrollSuspended(cs, placed);
        clientMutexRelease();
        s_view3dScrollHeld = placed;
    }
    if (placed) view3dPlaceWindow(cs);
    view3dMapFrame(want);
    photoFrame(cs);

    {
        int saved = sdl3DrawScene3dTakePictureResult();
        if (saved != 0) {
            SDL_snprintf(s_view3dPictureNote, sizeof(s_view3dPictureNote),
                         saved > 0 ? "Saved a picture to %s"
                                   : "The picture could not be saved to %s",
                         s_view3dPicturePath);
            s_view3dPictureNoteUntil = SDL_GetTicks() + VIEW3D_NOTICE_MS;
        }
    }
    if (SDL_GetTicks() < s_view3dPictureNoteUntil) {
        ImDrawList *dl   = ImGui::GetForegroundDrawList();
        ImVec2      size = ImGui::CalcTextSize(s_view3dPictureNote);
        ImVec2      pos((io.DisplaySize.x - size.x) * 0.5f,
                        (float)MENU_BAR_HEIGHT + 12.0f);
        dl->AddRectFilled(ImVec2(pos.x - 8.0f, pos.y - 5.0f),
                          ImVec2(pos.x + size.x + 8.0f, pos.y + size.y + 5.0f),
                          IM_COL32(0, 0, 0, 200), 4.0f);
        dl->AddText(pos, IM_COL32(255, 255, 255, 255), s_view3dPictureNote);
    } else if (s_view3dNoticeText != nullptr && SDL_GetTicks() < s_view3dNoticeUntil) {
        ImDrawList *dl   = ImGui::GetForegroundDrawList();
        ImVec2      size = ImGui::CalcTextSize(s_view3dNoticeText);
        ImVec2      pos((io.DisplaySize.x - size.x) * 0.5f,
                        (float)MENU_BAR_HEIGHT + 12.0f);
        dl->AddRectFilled(ImVec2(pos.x - 8.0f, pos.y - 5.0f),
                          ImVec2(pos.x + size.x + 8.0f, pos.y + size.y + 5.0f),
                          IM_COL32(0, 0, 0, 200), 4.0f);
        dl->AddText(pos, IM_COL32(255, 255, 255, 255), s_view3dNoticeText);
    }
}

#if defined(WINBOLO_VOICE)
/* The voice glyphs beside the 3D view's names, made on the main renderer. */
static TankLabelCache s_view3dVoiceCache;

/* The voice glyph a tank's name carries in the classic view and the full
 * screen map, after the name the 3D view centred on (cx, cy), when the same
 * facts give it one there (tankLabelVoiceShown): the same glyph and alpha,
 * at three quarters of the text's height, over the same black shadow a glyph
 * pixel down and right, a little gap after the name. The flag or bot chip
 * the 2D label has between the two rides on the tank's aerial here. */
static void view3dNameVoice(ImDrawList *dl, float cx, float cy,
                            const char *text, uint8_t playerNum) {
    TankLabelFacts facts;
    if (playerNum >= MAX_TANKS) return;
    tankLabelFactsLive(playerNum, &facts);
    if (!tankLabelVoiceShown(&facts)) return;
    SDL_Renderer *r = s_renderer ? s_renderer : sdl3DrawGetRenderer();
    if (r != s_view3dVoiceCache.renderer) {
        tankLabelCacheFlush(&s_view3dVoiceCache);
        s_view3dVoiceCache.renderer = r;
    }
    ImVec2 size = ImGui::CalcTextSize(text);
    float h = size.y;
    SDL_Texture *tex = tankLabelVoiceTexture(&s_view3dVoiceCache, r,
                                             facts.voice,
                                             (int)(h * 0.75f + 0.5f));
    if (tex == nullptr) return;
    float vw = 0.0f, vh = 0.0f;
    SDL_GetTextureSize(tex, &vw, &vh);
    float shOff = h * (1.0f / 13.0f);
    if (shOff < 1.0f) shOff = 1.0f;
    float x = SDL_floorf(cx - size.x * 0.5f) + size.x + h * (2.0f / 13.0f);
    float y = SDL_floorf(cy - size.y * 0.5f) + (h - vh) * 0.5f;
    ImU32 alpha = tankLabelVoiceAlpha(facts.voice);
    dl->AddImage((ImTextureID)tex, ImVec2(x + shOff, y + shOff),
                 ImVec2(x + shOff + vw, y + shOff + vh), ImVec2(0, 0),
                 ImVec2(1, 1), IM_COL32(0, 0, 0, alpha));
    dl->AddImage((ImTextureID)tex, ImVec2(x, y), ImVec2(x + vw, y + vh),
                 ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, alpha));
}
#endif

/* Draws the corner map's picture for this frame, before the ImGui frame is
 * built: the target switch belongs between whole draws and not in the middle
 * of a draw list. Drawn on the main renderer from the snapshot the 3D scene
 * was just drawn from, so the sim is not read a second time, at the side the
 * last frame placed the map at. Every frame takes the snapshot, shown or not,
 * so a later frame never draws from a stale one. */
static void view3dInsetRenderOffscreen(void) {
    const OverviewSnapshot *snap = sdl3DrawScene3dTakeSnapshot();
    int px = s_view3dInsetPx;
    s_view3dInsetPx = 0;
    s_view3dInsetDrawn = false;
    s_view3dInsetTankShown = false;
    if (snap == nullptr || px <= 0 || s_renderer == nullptr ||
        !sdl3DrawIsScene3d()) {
        return;
    }
    if (s_view3dInset == nullptr) {
        s_view3dInset = overviewViewCreate();
        if (s_view3dInset == nullptr) return;
        OverviewCamera *cam = overviewViewCamera(s_view3dInset);
        overviewCameraSetZoomScale(cam, gameFrontView3dInsetZoom);
        cam->follow = true;
        overviewViewSetFollowTank(s_view3dInset, true);
    }
    /* No gunsight sprite: the scene shows the gunsight, and the overview's
       own copy of the sprite is kept on the pop-out's renderer. The view's
       render always leaves the window's target, so the one found on entry
       is put back. */
    SDL_Texture *prevTarget = SDL_GetRenderTarget(s_renderer);
    /* The main renderer's padded sprite copy goes with its sheet, as it
       does for the full screen map. */
    const SpriteAtlas *insetAtlas = nullptr;
    SDL_Texture *insetSprites = sdl3DrawGetSpritesTexture(&insetAtlas);
    overviewViewRenderOffscreen(s_view3dInset, s_renderer,
                                sdl3DrawGetTilesTexture(),
                                sdl3DrawGetSheetScale(), insetSprites,
                                insetAtlas, nullptr, px, px, snap, false);
    SDL_SetRenderTarget(s_renderer, prevTarget);
    s_view3dInsetDrawn = overviewViewGetTexture(s_view3dInset) != nullptr;

    /* The tank, for the camera wedge, only where the map drew it: not while
       dead, not through the death's black, and not when the filter that
       decides which tanks the map shows left it out. */
    float tx = 0.0f, ty = 0.0f;
    /* A camera moved off the tank has the wedge where it looks, and none
       once that is off this map's picture. */
    const Scene3dView *scene = sdl3DrawScene3dView();
    const Scene3dCamera *sceneCam =
        scene != nullptr ? scene3dViewCamera(scene) : nullptr;
    bool camOff = (s_view3dCam.free || s_view3dCam.returning) &&
                  sceneCam != nullptr;
    if (camOff && s_view3dInsetDrawn && !overviewSnapshotBlackout(snap)) {
        float sx = 0.0f, sy = 0.0f;
        overviewCameraWorldToScreen(overviewViewCamera(s_view3dInset), px, px,
                                    sceneCam->focus[0], sceneCam->focus[2],
                                    &sx, &sy);
        if (sx >= 0.0f && sy >= 0.0f && sx < (float)px && sy < (float)px) {
            s_view3dInsetTankSX    = sx;
            s_view3dInsetTankSY    = sy;
            s_view3dInsetTankMapX  = sceneCam->focus[0];
            s_view3dInsetTankMapY  = sceneCam->focus[2];
            s_view3dInsetTankShown = true;
        }
    } else if (!camOff && s_view3dInsetDrawn && !overviewSnapshotBlackout(snap) &&
        overviewSnapshotSelfDrawn(snap) &&
        overviewSnapshotTankPos(snap, &tx, &ty)) {
        overviewCameraWorldToScreen(overviewViewCamera(s_view3dInset), px, px,
                                    tx, ty, &s_view3dInsetTankSX,
                                    &s_view3dInsetTankSY);
        s_view3dInsetTankMapX  = tx;
        s_view3dInsetTankMapY  = ty;
        s_view3dInsetTankShown = true;
    }
}

/* The corner map's wheel, drag and grip, as two items over its
 * square at (left, top), size pixels a side, in the in-window frame's
 * window. The wheel steps the zoom, the player's tank staying in the middle;
 * a left drag moves the square about the scene, whose corner is (rx, ry);
 * the grip on the top right corner resizes it. Nothing here builds, moves
 * the build cursor or the gunsight, or changes the pointer: the camera is
 * driven directly. True while the pointer is over the map or one of its
 * items is held, for the scene to leave the pointer alone. */
static bool view3dInsetInput(float rx, float ry, float left, float top,
                             float size, float rw, float rh) {
    ImGuiIO &io = ImGui::GetIO();
    OverviewCamera *cam = overviewViewCamera(s_view3dInset);
    int px = (int)size;

    /* Overlap allowed, so the grip submitted after it takes the corner, and
       no nav, so the keyboard never makes either the active item. */
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetCursorScreenPos(ImVec2(left, top));
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##View3dInset", ImVec2(size, size));
    bool mapHovered = ImGui::IsItemHovered();
    bool mapHeld    = ImGui::IsItemActive();
    if (ImGui::IsItemActivated()) {
        s_view3dInsetMoveFromX = left - rx;
        s_view3dInsetMoveFromY = top - ry;
    }
    bool mapLetGo   = ImGui::IsItemDeactivated();

    ImGui::SetCursorScreenPos(ImVec2(left + size - VIEW3D_INSET_GRIP, top));
    ImGui::InvisibleButton("##View3dInsetGrip",
                           ImVec2(VIEW3D_INSET_GRIP, VIEW3D_INSET_GRIP));
    bool gripHovered = ImGui::IsItemHovered();
    bool gripHeld    = ImGui::IsItemActive();
    if (ImGui::IsItemActivated()) s_view3dInsetGripFrom = size;
    bool gripLetGo   = ImGui::IsItemDeactivated();
    ImGui::PopItemFlag();

    if (gripHeld) {
        ImVec2 from = io.MouseClickedPos[ImGuiMouseButton_Left];
        ImVec2 at   = ImGui::GetMousePos();
        float want = scene3dInsetClampSize(
            scene3dInsetDragSize(s_view3dInsetGripFrom, at.x - from.x,
                                 at.y - from.y),
            rw, rh);
        if (want != gameFrontView3dInsetSize) gameFrontView3dInsetSize = want;
    }
    if (mapHeld && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        /* The square goes with the pointer and stays inside the scene. */
        ImVec2 from = io.MouseClickedPos[ImGuiMouseButton_Left];
        ImVec2 at   = ImGui::GetMousePos();
        float x = s_view3dInsetMoveFromX + at.x - from.x;
        float y = s_view3dInsetMoveFromY + at.y - from.y;
        if (x > rw - size) x = rw - size;
        if (y > rh - size) y = rh - size;
        if (x < 0.0f) x = 0.0f;
        if (y < 0.0f) y = 0.0f;
        gameFrontView3dInsetX = SDL_floorf(x);
        gameFrontView3dInsetY = SDL_floorf(y);
    }
    if (gripLetGo || mapLetGo) gameFrontSaveWindowSettings();

    if (cam != nullptr) {
        if ((mapHovered || gripHovered) && io.MouseWheel != 0.0f) {
            /* The camera follows the tank, so the zoom keeps it in the
               middle. */
            ImVec2 at = ImGui::GetMousePos();
            overviewCameraZoomAt(cam, px, px, at.x - left, at.y - top,
                                 io.MouseWheel > 0.0f ? 1 : -1);
            float zoom = overviewCameraZoomScale(cam);
            if (zoom != gameFrontView3dInsetZoom) {
                gameFrontView3dInsetZoom = zoom;
                gameFrontSaveWindowSettings();
            }
        }
    }

    ImVec2 at = ImGui::GetMousePos();
    bool over = at.x >= left && at.x < left + size && at.y >= top &&
                at.y < top + size;
    return over || mapHeld || gripHeld;
}

/* The corner map's picture at (left, top), size pixels a side: the classic
 * map round the player, north up, with a wedge on the player's tank opening
 * the way the 3D camera looks, as wide as it sees, and the grip in the top
 * right corner. No wedge without a camera. */
static void view3dInsetDraw(ImDrawList *dl, float left, float top, float size,
                            const Scene3dCamera *camera) {
    ImVec2 lo(left, top), hi(left + size, top + size);
    dl->AddRectFilled(lo, hi, IM_COL32(0, 0, 0, 200), 3.0f);
    SDL_Texture *tex = overviewViewGetTexture(s_view3dInset);
    int texW = 0, texH = 0;
    overviewViewGetSize(s_view3dInset, &texW, &texH);
    if (s_view3dInsetDrawn && tex != nullptr && texW > 0 && texH > 0) {
        /* While the grip is dragged the picture is a frame behind the size,
           and is stretched to it for that frame. */
        imguiPushNearestSamplingOn(dl);
        dl->AddImage((ImTextureID)tex, lo, hi);
        imguiPopNearestSamplingOn(dl);
        if (s_view3dInsetTankShown && camera != nullptr) {
            float sx = left + s_view3dInsetTankSX * size / (float)texW;
            float sy = top + s_view3dInsetTankSY * size / (float)texH;
            /* As wide as the camera sees across, and longer on a larger map:
               a fan from the tank, solid there and fading to nothing at its
               far edge, with its two sides drawn in the same way. */
            float half = scene3dInsetWedgeHalfAngle(camera->fovY, camera->viewW,
                                                    camera->viewH);
            float length = size * VIEW3D_INSET_WEDGE_SHARE;
            if (length < VIEW3D_INSET_WEDGE) length = VIEW3D_INSET_WEDGE;
            float arc[VIEW3D_INSET_WEDGE_ARC * 2];
            scene3dInsetWedgeArc(sx, sy, camera->yaw, length, half,
                                 VIEW3D_INSET_WEDGE_ARC, arc);
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            const ImU32 inner = IM_COL32(255, 255, 255, 120);
            const ImU32 outer = IM_COL32(255, 255, 255, 0);
            dl->PushClipRect(lo, hi, true);
            dl->PrimReserve((VIEW3D_INSET_WEDGE_ARC - 1) * 3,
                            VIEW3D_INSET_WEDGE_ARC + 1);
            ImDrawIdx first = (ImDrawIdx)dl->_VtxCurrentIdx;
            dl->PrimWriteVtx(ImVec2(sx, sy), uv, inner);
            for (int i = 0; i < VIEW3D_INSET_WEDGE_ARC; i++) {
                dl->PrimWriteVtx(ImVec2(arc[i * 2], arc[i * 2 + 1]), uv, outer);
            }
            for (int i = 0; i < VIEW3D_INSET_WEDGE_ARC - 1; i++) {
                dl->PrimWriteIdx(first);
                dl->PrimWriteIdx((ImDrawIdx)(first + 1 + i));
                dl->PrimWriteIdx((ImDrawIdx)(first + 2 + i));
            }
            /* The sides: a strip a pixel and a half wide along each, from
               nearly solid at the tank to clear at the far end. */
            for (int s = 0; s < 2; s++) {
                float ex = arc[s == 0 ? 0 : (VIEW3D_INSET_WEDGE_ARC - 1) * 2];
                float ey = arc[s == 0 ? 1 : (VIEW3D_INSET_WEDGE_ARC - 1) * 2 + 1];
                float dx = ex - sx, dy = ey - sy;
                float len = SDL_sqrtf(dx * dx + dy * dy);
                if (len <= 0.0f) continue;
                float px = -dy / len * 0.75f, py = dx / len * 0.75f;
                dl->PrimReserve(6, 4);
                ImDrawIdx q = (ImDrawIdx)dl->_VtxCurrentIdx;
                dl->PrimWriteVtx(ImVec2(sx + px, sy + py), uv, IM_COL32(255, 255, 255, 220));
                dl->PrimWriteVtx(ImVec2(ex + px, ey + py), uv, outer);
                dl->PrimWriteVtx(ImVec2(ex - px, ey - py), uv, outer);
                dl->PrimWriteVtx(ImVec2(sx - px, sy - py), uv, IM_COL32(255, 255, 255, 220));
                dl->PrimWriteIdx(q);
                dl->PrimWriteIdx((ImDrawIdx)(q + 1));
                dl->PrimWriteIdx((ImDrawIdx)(q + 2));
                dl->PrimWriteIdx(q);
                dl->PrimWriteIdx((ImDrawIdx)(q + 2));
                dl->PrimWriteIdx((ImDrawIdx)(q + 3));
            }
            dl->PopClipRect();
        }
    }
    dl->AddRect(lo, hi, IM_COL32(200, 210, 220, 170), 3.0f);
    /* The grip: three short diagonal strokes in the top right corner. */
    for (int i = 1; i <= 3; i++) {
        float d = (float)i * 3.0f;
        dl->AddLine(ImVec2(hi.x - d - 1.0f, lo.y + 2.0f),
                    ImVec2(hi.x - 2.0f, lo.y + d + 1.0f),
                    IM_COL32(220, 225, 230, 200), 1.0f,
                    ImDrawFlags_StrokeLegacy);
    }
}

#endif /* WINBOLO_SCENE3D */

/* The marks over the 3D scene, drawn with ImGui over the picture: by the
 * desktop over its own view, and by the web client (src/wasm/web3d.c) over
 * the one it draws on its WebGPU canvas, through sdl3ImguiView3dMarksDraw. */
#if defined(WINBOLO_SCENE3D) || defined(__EMSCRIPTEN__)
/* Text centred on a point with a dark edge, so it reads over any ground. */
static void view3dText(ImDrawList *dl, float cx, float cy, ImU32 colour,
                       const char *text) {
    ImVec2 size = ImGui::CalcTextSize(text);
    ImVec2 pos(SDL_floorf(cx - size.x * 0.5f), SDL_floorf(cy - size.y * 0.5f));
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 220), text);
    dl->AddText(pos, colour, text);
}

/* The window's pixels to one of the picture's: 1 on the desktop, where the
 * picture is drawn at the window's size; less on the web, where it is drawn
 * at the screen's own pixels (sdl3ImguiView3dMarksDraw). What the view says
 * of where things are in its picture is multiplied by it. */
static float s_view3dPicScale = 1.0f;

/* scene3dViewProject and scene3dViewNumberPoint in the window's pixels. */
static bool view3dProject(const Scene3dView *view, float mapX, float mapY,
                          float lift, float *sx, float *sy) {
    bool in = scene3dViewProject(view, mapX, mapY, lift, sx, sy);
    *sx *= s_view3dPicScale;
    *sy *= s_view3dPicScale;
    return in;
}

static bool view3dNumberPoint(const Scene3dView *view, float mapX, float mapY,
                              float *sx, float *sy) {
    bool in = scene3dViewNumberPoint(view, mapX, mapY, sx, sy);
    *sx *= s_view3dPicScale;
    *sy *= s_view3dPicScale;
    return in;
}

/* The tanks the last render drew, with their places in the window's
 * pixels: the view's own list where the two are the same. */
static const Scene3dViewTank *view3dTanks(const Scene3dView *view, int *count) {
    *count = scene3dViewTankCount(view);
    const Scene3dViewTank *tanks = scene3dViewTanks(view);
    if (s_view3dPicScale == 1.0f || tanks == nullptr) return tanks;
    static Scene3dViewTank scaled[MAX_TANKS];
    if (*count > MAX_TANKS) *count = MAX_TANKS;
    for (int i = 0; i < *count; i++) {
        scaled[i] = tanks[i];
        scaled[i].x *= s_view3dPicScale;
        scaled[i].y *= s_view3dPicScale;
    }
    return scaled;
}

/* How far inside the scene's edge an arrow sits, the most arrows drawn at
 * once, and how far away a pillbox or base may be and still get one, in
 * squares. */
#define VIEW3D_ARROW_INSET  34.0f
#define VIEW3D_ARROW_MOST   10
#define VIEW3D_ARROW_RANGE  90.0f

/* The HUD panels over the scene, each as left, top, right and bottom from
 * the scene's corner: the build strip, the status column and the newswire.
 * A thing drawn under one of them is not in sight, whatever the camera says. */
enum { VIEW3D_PANEL_BUILD, VIEW3D_PANEL_STATUS, VIEW3D_PANEL_NEWSWIRE, VIEW3D_PANELS };
static float s_view3dPanel[VIEW3D_PANELS][4];

static bool view3dUnderPanel(float sx, float sy, int first, int last) {
    for (int i = first; i <= last; i++) {
        const float *r = s_view3dPanel[i];
        if (r[2] > r[0] && sx >= r[0] && sx <= r[2] && sy >= r[1] && sy <= r[3]) {
            return true;
        }
    }
    return false;
}

/* Where this frame's arrows are, so the next can tell it is beside one. */
static ImVec2 s_view3dArrowAt[VIEW3D_ARROW_MOST + MAX_TANKS + 1];
static int    s_view3dArrowCount = 0;

/* The part of the picture the player's own tank and the marks over it take,
 * as left, top, right and bottom on the screen: the tank's name point is
 * over its hull, so the box reaches further down than up. No arrow is drawn
 * in it. */
static float s_view3dOwnTank[4];
static bool  s_view3dOwnTankShown = false;

/* Where the last frame's base stock marks were, as left, top, right and
 * bottom from the scene's corner, for the next frame's labels to keep off. */
static float s_view3dStockBox[4];
static bool  s_view3dStockShown = false;

/* An arrow at the scene's edge towards a point of the map that is out of the
 * picture or under a HUD panel, with a few letters beside it. Nothing is
 * drawn for a point that shows in the picture. An arrow whose place is on
 * the player's own tank goes along its edge to the tank's nearer side. */
static void view3dEdgeArrow(ImDrawList *dl, const Scene3dView *view, float rx,
                            float ry, float rw, float rh, const float clear[4],
                            float mapX, float mapY, ImU32 colour,
                            const char *text) {
    float sx = 0.0f, sy = 0.0f;
    /* Kept to the classic view's squares, nothing outside them is pointed
       at: the classic view shows nothing of it. */
    if (!sdl3DrawScene3dWindowHas(mapX, mapY)) return;
    if (view3dProject(view, mapX, mapY, 0.4f, &sx, &sy) && sx >= 0.0f &&
        sy >= 0.0f && sx <= rw && sy <= rh &&
        !view3dUnderPanel(sx, sy, 0, VIEW3D_PANELS - 1)) {
        return;
    }
    float dx = 0.0f, dy = 0.0f;
    if (!scene3dViewDirection(view, mapX, mapY, &dx, &dy)) return;
    /* From the middle of the scene along (dx, dy) to the edge of the part
       the HUD panels leave clear, a little inside it. */
    float cx = rw * 0.5f, cy = rh * 0.5f;
    float toX = dx > 0.0f ? clear[2] - VIEW3D_ARROW_INSET - cx
                          : cx - clear[0] - VIEW3D_ARROW_INSET;
    float toY = dy > 0.0f ? clear[3] - VIEW3D_ARROW_INSET - cy
                          : cy - clear[1] - VIEW3D_ARROW_INSET;
    if (toX < 8.0f || toY < 8.0f) return;
    float tx = SDL_fabsf(dx) > 1.0e-4f ? toX / SDL_fabsf(dx) : 1.0e9f;
    float ty = SDL_fabsf(dy) > 1.0e-4f ? toY / SDL_fabsf(dy) : 1.0e9f;
    float t  = tx < ty ? tx : ty;
    ImVec2 at(rx + cx + dx * t, ry + cy + dy * t);
    if (s_view3dOwnTankShown) {
        /* The words sit 14 to 16 pixels in from the arrow, so the test is of
           a point between the two. */
        float px = at.x - dx * 8.0f, py = at.y - dy * 7.0f;
        const float *k = s_view3dOwnTank;
        if (px > k[0] && px < k[2] && py > k[1] && py < k[3]) {
            if (ty <= tx) {
                float mid = (k[0] + k[2]) * 0.5f;
                at.x = at.x < mid ? k[0] - 24.0f : k[2] + 24.0f;
                float lo = rx + clear[0] + VIEW3D_ARROW_INSET;
                float hi = rx + clear[2] - VIEW3D_ARROW_INSET;
                if (at.x < lo || at.x > hi) return;
            } else {
                at.y = k[1];
                if (at.y < ry + clear[1] + VIEW3D_ARROW_INSET) return;
            }
        }
    }
    const float len = 13.0f, half = 8.0f;
    ImVec2 tip(at.x + dx * len, at.y + dy * len);
    ImVec2 a(at.x - dy * half, at.y + dx * half);
    ImVec2 b(at.x + dy * half, at.y - dx * half);
    dl->AddTriangleFilled(tip, a, b, colour);
    dl->AddTriangle(tip, a, b, IM_COL32(0, 0, 0, 220), 1.5f,
                    ImDrawFlags_StrokeLegacy);
    /* The words are left off an arrow that sits beside one drawn already
       this frame, where they would lie over each other. */
    bool crowded = false;
    for (int i = 0; i < s_view3dArrowCount; i++) {
        if (SDL_fabsf(s_view3dArrowAt[i].x - at.x) < 64.0f &&
            SDL_fabsf(s_view3dArrowAt[i].y - at.y) < 18.0f) {
            crowded = true;
            break;
        }
    }
    if (s_view3dArrowCount < VIEW3D_ARROW_MOST + MAX_TANKS + 1) {
        s_view3dArrowAt[s_view3dArrowCount++] = at;
    }
    if (!crowded && text != nullptr && text[0] != '\0') {
        view3dText(dl, at.x - dx * 16.0f, at.y - dy * 14.0f,
                   IM_COL32(255, 255, 255, 255), text);
    }
}

/* Whether a rectangle of the scene, as left, top, right and bottom from its
 * corner, meets any of the HUD panels over it. */
static bool view3dMeetsPanel(const float r[4]) {
    for (int i = 0; i < VIEW3D_PANELS; i++) {
        const float *p = s_view3dPanel[i];
        if (p[2] > p[0] && r[0] < p[2] && p[0] < r[2] && r[1] < p[3] && p[1] < r[3]) {
            return true;
        }
    }
    return false;
}

/* The colour of a mark's bar for how full it is: the armour bar over the
 * player's own tank and the base stock bars share it. */
static ImU32 view3dBarColour(float frac) {
    return frac > 0.5f  ? IM_COL32(90, 220, 100, 255)
         : frac > 0.25f ? IM_COL32(240, 200, 70, 255)
                        : IM_COL32(235, 80, 70, 255);
}

/* A bar of a mark, w by h from (x, y) on the screen, frac of it filled, on a
 * dark frame a pixel wider all round. */
static void view3dBar(ImDrawList *dl, float x, float y, float w, float h,
                      float frac) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    dl->AddRectFilled(ImVec2(x - 1.0f, y - 1.0f), ImVec2(x + w + 1.0f, y + h + 1.0f),
                      IM_COL32(0, 0, 0, 200), 2.0f);
    if (frac > 0.0f) {
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w * frac, y + h),
                          view3dBarColour(frac), 1.0f);
    }
}

/* The length and height of a mark's bar: the armour bar over the player's
 * own tank and each of the base stock bars. The tank's is the longer. */
#define VIEW3D_BAR_W      46.0f
#define VIEW3D_BAR_H      6.0f
#define VIEW3D_TANK_BAR_W 60.0f
#define VIEW3D_PILL_BAR_W 34.0f
#define VIEW3D_PILL_BAR_H 5.0f

/* The base stock marks: a bar each for shells, mines and armour, shells at
 * the top as in the status panel, each with the icon the status panel draws
 * beside it at twice the classic frame's size, on a dark plate. */
#define VIEW3D_STOCK_ICON_SCALE 2.0f
#define VIEW3D_STOCK_PAD        3.0f
#define VIEW3D_STOCK_ROW_GAP    1.0f
#define VIEW3D_STOCK_ICON_GAP   4.0f

/* The marks over the 3D scene: the armour bar over the player's own tank,
 * the arrows at the edge, the marker over the builder and the stock bars
 * over a base. Each has a setting. A client is told the armour of its own
 * tank only, so no other tank gets a bar; and the allied tanks it gets
 * arrows to are the ones the server is showing it, which the view drew. The
 * one base that gets stock bars is the one whose stock the status panel
 * shows, read as the panel reads it, so the bars show nothing the panel does
 * not. */
static void view3dHud(ClientSim *cs, ImDrawList *dl, const Scene3dView *view,
                      float rx, float ry, float rw, float rh,
                      const float clear[4]) {
    struct Item { float x, y, d2; BYTE number; bool base; };
    Item  items[MAX_TANKS * 2 + 4];
    int   itemCount = 0;
    BYTE  armour = 0, armourFull = 0;
    bool  alive = false, builderOut = false;
    float builderX = 0.0f, builderY = 0.0f, selfX = 0.0f, selfY = 0.0f;
    bool  stockShown = false;
    float stockX = 0.0f, stockY = 0.0f;
    BYTE  stock[3] = { 0, 0, 0 }, stockFull[3] = { 0, 0, 0 };
    s_view3dArrowCount = 0;
    s_view3dStockShown = false;
    if (cs == nullptr || view == nullptr) return;
    if (!gameFrontView3dHudArmour && !gameFrontView3dHudArrows &&
        !gameFrontView3dHudBuilder && !gameFrontView3dHudBaseStock) {
        return;
    }

    clientMutexWaitFor();
    alive = clientSimIsMyTankAlive(cs);
    if (alive) {
        BYTE shells = 0, mines = 0, trees = 0;
        clientSimGetTankStats(cs, &shells, &mines, &armour, &trees);
        clientSimGetTankFullStats(cs, &shells, &mines, &armourFull, &trees);
        clientSimGetMyTankMapPosF(cs, &selfX, &selfY);
        builderOut = clientSimGetMyLgmMapPosF(cs, &builderX, &builderY);
    }
    if (alive && gameFrontView3dHudBaseStock) {
        BYTE b = clientSimGetStatusBase(cs);
        BYTE x = 0, y = 0, owner = NEUTRAL;
        if (b != 0 && clientSimGetBase(cs, b, &x, &y, &owner) &&
            clientSimGetBaseStats(cs, b, &stock[0], &stock[1], &stock[2])) {
            clientSimGetBaseFullStats(cs, &stockFull[0], &stockFull[1], &stockFull[2]);
            stockX = (float)x + 0.5f;
            stockY = (float)y + 0.5f;
            stockShown = true;
        }
    }
    if (alive && gameFrontView3dHudArrows) {
        BYTE me = clientSimGetMyPlayerNum(cs);
        for (int pass = 0; pass < 2; pass++) {
            BYTE count = pass == 0 ? clientSimGetPillCount(cs)
                                   : clientSimGetBaseCount(cs);
            for (BYTE i = 1; i <= count; i++) {
                BYTE x = 0, y = 0, owner = NEUTRAL, pillArmour = 0;
                bool inTank = false;
                bool have = pass == 0
                    ? clientSimGetPill(cs, i, &x, &y, &owner, &pillArmour, &inTank)
                    : clientSimGetBase(cs, i, &x, &y, &owner);
                if (!have || inTank || owner == NEUTRAL ||
                    (owner != me && !clientSimIsPlayerAlly(cs, owner, me))) {
                    continue;
                }
                if (itemCount >= (int)(sizeof(items) / sizeof(items[0]))) break;
                Item *it = &items[itemCount++];
                it->x = (float)x + 0.5f;
                it->y = (float)y + 0.5f;
                it->d2 = (it->x - selfX) * (it->x - selfX) +
                         (it->y - selfY) * (it->y - selfY);
                it->number = (BYTE)(i - 1);
                it->base = pass == 1;
            }
        }
    }
    clientMutexRelease();

    int tankCount = 0;
    const Scene3dViewTank *tanks = view3dTanks(view, &tankCount);

    s_view3dOwnTankShown = false;
    for (int i = 0; i < tankCount; i++) {
        const Scene3dViewTank *t = &tanks[i];
        if (t->relation != SCENE3D_VIEW_TANK_SELF || !t->inView) continue;
        s_view3dOwnTank[0] = rx + t->x - 96.0f;
        s_view3dOwnTank[1] = ry + t->y - 30.0f;
        s_view3dOwnTank[2] = rx + t->x + 96.0f;
        s_view3dOwnTank[3] = ry + t->y + 200.0f;
        s_view3dOwnTankShown = true;
        break;
    }

    if (gameFrontView3dHudArrows) {
        int drawn = 0;
        for (int i = 0; i < tankCount; i++) {
            const Scene3dViewTank *t = &tanks[i];
            if (t->relation != SCENE3D_VIEW_TANK_ALLY) continue;
            if (t->inView && !view3dUnderPanel(t->x, t->y, 0, VIEW3D_PANELS - 1)) continue;
            view3dEdgeArrow(dl, view, rx, ry, rw, rh, clear, t->mapX, t->mapY,
                            IM_COL32(110, 230, 120, 240), t->name);
            drawn++;
        }
        /* The player's pillboxes and bases, and allies', nearest first. */
        for (int n = 0; n < itemCount && drawn < VIEW3D_ARROW_MOST; n++) {
            int best = -1;
            for (int i = 0; i < itemCount; i++) {
                if (items[i].d2 >= 0.0f && (best < 0 || items[i].d2 < items[best].d2)) {
                    best = i;
                }
            }
            if (best < 0 ||
                items[best].d2 > VIEW3D_ARROW_RANGE * VIEW3D_ARROW_RANGE) {
                break;
            }
            /* The number is given only where the status panel gives it:
               with Pillbox Labels or Base Labels on. */
            char text[12];
            if (items[best].base ? showBaseLabels : showPillLabels) {
                SDL_snprintf(text, sizeof(text), "%s %d",
                             items[best].base ? "Base" : "Pill",
                             (int)items[best].number);
            } else {
                SDL_snprintf(text, sizeof(text), "%s",
                             items[best].base ? "Base" : "Pill");
            }
            view3dEdgeArrow(dl, view, rx, ry, rw, rh, clear, items[best].x, items[best].y,
                            items[best].base ? IM_COL32(250, 220, 90, 240)
                                             : IM_COL32(240, 140, 70, 240),
                            text);
            items[best].d2 = -1.0f;
            drawn++;
        }
    }

    if (gameFrontView3dHudPillArmour) {
        /* A bar over each pillbox in sight for the armour it has left, a
           little shorter than a tank's and just under where its number
           goes. One under a panel is left out, as its number is. */
        int pillCount = scene3dViewPillCount(view);
        const Scene3dViewPill *pills = scene3dViewPills(view);
        for (int i = 0; i < pillCount; i++) {
            float px = 0.0f, py = 0.0f;
            if (!view3dNumberPoint(view, pills[i].mapX, pills[i].mapY, &px, &py)) continue;
            if (px < 0.0f || py < 0.0f || px > rw || py > rh) continue;
            if (view3dUnderPanel(px, py, 0, VIEW3D_PANELS - 1)) continue;
            view3dBar(dl, SDL_floorf(rx + px - VIEW3D_PILL_BAR_W * 0.5f),
                      SDL_floorf(ry + py + 10.0f), VIEW3D_PILL_BAR_W,
                      VIEW3D_PILL_BAR_H,
                      (float)pills[i].armour / (float)SCENE3D_VIEW_PILL_ARMOUR_FULL);
        }
    }

    if (gameFrontView3dHudArmour && alive && armourFull > 0) {
        for (int i = 0; i < tankCount; i++) {
            const Scene3dViewTank *t = &tanks[i];
            if (t->relation != SCENE3D_VIEW_TANK_SELF || !t->inView) continue;
            float frac = (float)armour / (float)armourFull;
            const float w = VIEW3D_TANK_BAR_W, h = VIEW3D_BAR_H;
            view3dBar(dl, SDL_floorf(rx + t->x - w * 0.5f),
                      SDL_floorf(ry + t->y + 9.0f), w, h, frac);
            break;
        }
    }

    float nx = 0.0f, ny = 0.0f;
    /* Kept to the classic view's squares, a base outside them has no marks
       and the builder outside them no pointer. */
    if (!sdl3DrawScene3dWindowHas(stockX, stockY)) stockShown = false;
    if (!sdl3DrawScene3dWindowHas(builderX, builderY)) builderOut = false;
    if (stockShown && view3dNumberPoint(view, stockX, stockY, &nx, &ny)) {
        float uv[3][4];
        SDL_Texture *icon[3];
        int iconW = 0, iconH = 0;
        for (int k = 0; k < 3; k++) {
            icon[k] = sdl3DrawGetBaseStockIcon(k, uv[k], &iconW, &iconH);
        }
        float iw = (float)iconW * VIEW3D_STOCK_ICON_SCALE;
        float ih = (float)iconH * VIEW3D_STOCK_ICON_SCALE;
        float rowH = ih > VIEW3D_BAR_H + 2.0f ? ih : VIEW3D_BAR_H + 2.0f;
        float bw = 2.0f * VIEW3D_STOCK_PAD + (iw > 0.0f ? iw + VIEW3D_STOCK_ICON_GAP : 0.0f) +
                   VIEW3D_BAR_W;
        float bh = 2.0f * VIEW3D_STOCK_PAD + 3.0f * rowH + 2.0f * VIEW3D_STOCK_ROW_GAP;
        float halfLine = ImGui::GetTextLineHeight() * 0.5f;
        /* The base in the picture: its middle on the ground, and about how
           far it reaches from there, taken as the height of its number over
           the ground, never less than 16 pixels. */
        float gx = nx, gy = ny;
        view3dProject(view, stockX, stockY, 0.0f, &gx, &gy);
        float reach = gy - ny > 16.0f ? gy - ny : 16.0f;
        /* The player's own tank, when it is in the picture: from a little
           over its name point down to its foot, and 1.2 times as wide as it
           is tall there, never narrower than its armour bar. */
        bool  haveKeep = false;
        float keep[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        for (int i = 0; i < tankCount; i++) {
            const Scene3dViewTank *t = &tanks[i];
            if (t->relation != SCENE3D_VIEW_TANK_SELF || !t->inView) continue;
            float tx = 0.0f, ty = 0.0f;
            float tall = 16.0f;
            if (view3dProject(view, t->mapX, t->mapY, 0.0f, &tx, &ty) &&
                ty - t->y > tall) {
                tall = ty - t->y;
            }
            float half = tall * 0.6f > VIEW3D_TANK_BAR_W * 0.5f + 4.0f
                             ? tall * 0.6f : VIEW3D_TANK_BAR_W * 0.5f + 4.0f;
            keep[0] = t->x - half;
            keep[1] = t->y - halfLine - 8.0f;
            keep[2] = t->x + half;
            keep[3] = t->y + 1.6f * tall;
            haveKeep = true;
            break;
        }
        /* The places tried, first to last, as left and top: over the base's
           number; to the right of the base, then to its left, then under it;
           and last over the player's own tank, which is the only one tried
           when the tank is on the base. The first that lies in the picture,
           clear of the HUD panels and, but for the last, clear of the tank
           is taken. The labels are kept off the marks, and a label moved
           aside goes back to its own place only with 8 pixels clear round
           it, so the marks stand 10 pixels off the number's text. */
        float places[5][2] = {
            { nx - bw * 0.5f, ny - halfLine - 10.0f - bh },
            { gx + reach * 0.6f + 6.0f, gy - bh * 0.5f },
            { gx - reach * 0.6f - 6.0f - bw, gy - bh * 0.5f },
            { gx - bw * 0.5f, gy + reach * 0.6f + 6.0f },
            { (keep[0] + keep[2]) * 0.5f - bw * 0.5f, keep[1] - 2.0f - bh },
        };
        int placeCount = haveKeep ? 5 : 1;
        bool onBase = haveKeep && gx >= keep[0] && gx <= keep[2] &&
                      gy >= keep[1] && gy <= keep[3];
        bool placed = false;
        float box[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        for (int n = onBase ? placeCount - 1 : 0; n < placeCount && !placed; n++) {
            box[0] = SDL_floorf(places[n][0]);
            box[1] = SDL_floorf(places[n][1]);
            box[2] = box[0] + bw;
            box[3] = box[1] + bh;
            bool onTank = haveKeep && n < placeCount - 1 && box[0] < keep[2] &&
                          keep[0] < box[2] && box[1] < keep[3] && keep[1] < box[3];
            placed = !onTank && box[0] >= 0.0f && box[1] >= 0.0f &&
                     box[2] <= rw && box[3] <= rh && !view3dMeetsPanel(box);
        }
        if (placed) {
            SDL_memcpy(s_view3dStockBox, box, sizeof(s_view3dStockBox));
            s_view3dStockShown = true;
            float x0 = rx + box[0], y0 = ry + box[1];
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(rx + box[2], ry + box[3]),
                              IM_COL32(0, 0, 0, 190), 3.0f);
            for (int k = 0; k < 3; k++) {
                float rowTop = y0 + VIEW3D_STOCK_PAD + (float)k * (rowH + VIEW3D_STOCK_ROW_GAP);
                float barX = x0 + VIEW3D_STOCK_PAD;
                if (iw > 0.0f) {
                    if (icon[k] != nullptr) {
                        dl->AddImage((ImTextureID)icon[k], ImVec2(barX, rowTop),
                                     ImVec2(barX + iw, rowTop + ih),
                                     ImVec2(uv[k][0], uv[k][1]),
                                     ImVec2(uv[k][2], uv[k][3]));
                    }
                    barX += iw + VIEW3D_STOCK_ICON_GAP;
                }
                float frac = stockFull[k] > 0 ? (float)stock[k] / (float)stockFull[k] : 0.0f;
                view3dBar(dl, barX, SDL_floorf(rowTop + (rowH - VIEW3D_BAR_H) * 0.5f),
                          VIEW3D_BAR_W, VIEW3D_BAR_H, frac);
            }
        }
    }

    if (gameFrontView3dHudBuilder && builderOut) {
        float sx = 0.0f, sy = 0.0f;
        /* Over his head wherever he stands: up on a wall or a pillbox, or
           on the boards round one he is building, a pointer at a man's
           height over the ground would be drawn over him. */
        float lift = 0.75f + scene3dViewBuilderLift(view, builderX, builderY);
        if (view3dProject(view, builderX, builderY, lift, &sx, &sy) &&
            sx >= 0.0f && sy >= 0.0f && sx <= rw && sy <= rh &&
            !view3dUnderPanel(sx, sy, 0, VIEW3D_PANELS - 1)) {
            /* A pointer that bobs over the builder's head. */
            float bob = 3.0f * SDL_sinf((float)SDL_GetTicks() * 0.006f);
            ImVec2 tip(rx + sx, ry + sy - 4.0f + bob);
            ImVec2 a(tip.x - 7.0f, tip.y - 12.0f), b(tip.x + 7.0f, tip.y - 12.0f);
            dl->AddTriangleFilled(tip, a, b, IM_COL32(255, 236, 120, 255));
            dl->AddTriangle(tip, a, b, IM_COL32(0, 0, 0, 220), 1.5f,
                            ImDrawFlags_StrokeLegacy);
        } else if (gameFrontView3dHudArrows) {
            view3dEdgeArrow(dl, view, rx, ry, rw, rh, clear, builderX, builderY,
                            IM_COL32(255, 236, 120, 240), "Builder");
        }
    }
}

/* A note on the 3D view's keys, over the top of the scene for a quarter of a
 * minute the first time the view comes up in a game, and never again: the
 * prefs remember it was shown. Where the scene clear of the panels is too
 * narrow or too short for the full sentences without their covering much of
 * it, the note is in short lines and stays for less time. */
#define VIEW3D_HINT_MS 15000
#define VIEW3D_HINT_SHORT_MS 7000
#define VIEW3D_HINT_SHORT_BELOW_H 420.0f
static void view3dHint(ImDrawList *dl, float rx, float ry, float rw, float rh,
                       const float clear[4]) {
    static Uint64 until = 0;
    static bool shortNote = false;
    Uint64 now = SDL_GetTicks();
    if (until != 0 && now >= until) return;
    if (until == 0 && gameFrontView3dHintShown) return;

    keyItems keys;
    windowGetKeys(&keys);
    enum { HINT_LINES = 5 };
    const char *names[5];
    const int codes[5] = { keys.kiView3d, keys.kiView3dSlideUp,
                           keys.kiView3dSlideDown, keys.kiOverviewFollow,
                           keys.kiOverviewZoom };
    for (int i = 0; i < 5; i++) {
        const char *name = codes[i] > 0 ? SDL_GetScancodeName((SDL_Scancode)codes[i]) : "";
        names[i] = (name != nullptr && name[0] != '\0') ? name : "(no key)";
    }
    /* The scroll keys are the arrows unless the player has moved them. */
    bool arrows = keys.kiScrollUp == SDL_SCANCODE_UP &&
                  keys.kiScrollDown == SDL_SCANCODE_DOWN &&
                  keys.kiScrollLeft == SDL_SCANCODE_LEFT &&
                  keys.kiScrollRight == SDL_SCANCODE_RIGHT;
    /* With the zoom key unbound the wheel zooms by itself. */
    bool wheelAlone = keys.kiOverviewZoom <= 0;
    char lines[HINT_LINES][112];
    float clearW = clear[2] - clear[0];
    float widest = 0.0f;
    for (int pass = 0; pass < 2; pass++) {
        bool brief = pass == 1;
        if (brief && !shortNote) break;
        if (brief) {
            SDL_snprintf(lines[0], sizeof(lines[0]), "3D view: %s leaves it", names[0]);
            if (wheelAlone) {
                SDL_snprintf(lines[1], sizeof(lines[1]), "%s, %s: tilt; wheel: zoom",
                             names[1], names[2]);
            } else {
                SDL_snprintf(lines[1], sizeof(lines[1]), "%s, %s: tilt; %s+wheel: zoom",
                             names[1], names[2], names[4]);
            }
            SDL_snprintf(lines[2], sizeof(lines[2]), "%s: move; %s, Home: back",
                         arrows ? "Arrows" : "Scroll keys", names[3]);
            SDL_snprintf(lines[3], sizeof(lines[3]), "Right drag: look round");
            SDL_snprintf(lines[4], sizeof(lines[4]), "Left click: send builder");
        } else {
            SDL_snprintf(lines[0], sizeof(lines[0]), "3D view: %s goes back to the classic view", names[0]);
            if (wheelAlone) {
                SDL_snprintf(lines[1], sizeof(lines[1]),
                             "%s and %s tilt the camera, and the wheel zooms it",
                             names[1], names[2]);
            } else {
                SDL_snprintf(lines[1], sizeof(lines[1]),
                             "%s and %s tilt the camera, and %s with the wheel zooms it out and up",
                             names[1], names[2], names[4]);
            }
            SDL_snprintf(lines[2], sizeof(lines[2]),
                         "The %s move the camera off the tank, and %s or Home bring it back",
                         arrows ? "arrow keys" : "scroll keys", names[3]);
            SDL_snprintf(lines[3], sizeof(lines[3]), "Drag with the right button to look round");
            SDL_snprintf(lines[4], sizeof(lines[4]), "A left click sends the builder to that square");
        }
        widest = 0.0f;
        for (int i = 0; i < HINT_LINES; i++) {
            widest = SDL_max(widest, ImGui::CalcTextSize(lines[i]).x);
        }
        /* Which note it is is settled once, when it first comes up, so it
           does not change under the reader as the window is resized. */
        if (until == 0 && !brief) {
            shortNote = widest + 24.0f > clearW * 0.75f ||
                        rh < VIEW3D_HINT_SHORT_BELOW_H;
        }
    }
    if (until == 0) {
        gameFrontView3dHintShown = true;
        gameFrontSaveCurrentPrefs();
        until = now + (shortNote ? VIEW3D_HINT_SHORT_MS : VIEW3D_HINT_MS);
    }

    float lineH = ImGui::GetTextLineHeightWithSpacing();
    /* Fades out over its last second. */
    float left = (float)(until - now) / 1000.0f;
    int alpha = (int)(255.0f * SDL_min(left, 1.0f));
    float cx = SDL_floorf(rx + (clear[0] + clear[2]) * 0.5f);
    if (widest + 24.0f > rw) return;
    float top = ry + 14.0f;
    dl->AddRectFilled(ImVec2(cx - widest * 0.5f - 12.0f, top - 6.0f),
                      ImVec2(cx + widest * 0.5f + 12.0f,
                             top + lineH * (float)HINT_LINES + 4.0f),
                      IM_COL32(12, 16, 22, (alpha * 190) / 255), 5.0f);
    for (int i = 0; i < HINT_LINES; i++) {
        ImVec2 size = ImGui::CalcTextSize(lines[i]);
        dl->AddText(ImVec2(SDL_floorf(cx - size.x * 0.5f), top + lineH * (float)i),
                    IM_COL32(255, 255, 255, alpha), lines[i]);
    }
}

#if defined(__EMSCRIPTEN__)
/* The web client's marks over its 3D picture, at (rx, ry) by (rw, rh) in the
 * window, which the picture fills at picScale of the window's pixels to one
 * of its own. clearArea is the part no panel covers, as left, top, right and
 * bottom from (rx, ry), where the arrows keep to: NULL for all of it, as in
 * the classic view, where the panels lie outside the picture. The keys note
 * (view3dHint) is the desktop's alone: it names the camera's moves off the
 * tank and the look round, which the web's view does not have. */
extern "C" void sdl3ImguiView3dMarksDraw(void *drawList, ClientSim *cs,
                                         const Scene3dView *view, float rx,
                                         float ry, float rw, float rh,
                                         float picScale,
                                         const float *clearArea) {
    ImDrawList *dl = (ImDrawList *)drawList;
    if (dl == nullptr || view == nullptr) return;
    float clear[4] = { 0.0f, 0.0f, rw, rh };
    if (clearArea != nullptr) SDL_memcpy(clear, clearArea, sizeof(clear));
    s_view3dPicScale = picScale > 0.0f ? picScale : 1.0f;
    dl->PushClipRect(ImVec2(rx, ry), ImVec2(rx + rw, ry + rh), true);
    view3dHud(cs, dl, view, rx, ry, rw, rh, clear);
    dl->PopClipRect();
    s_view3dPicScale = 1.0f;
}
#endif

#endif /* WINBOLO_SCENE3D || __EMSCRIPTEN__ */

#if defined(WINBOLO_SCENE3D)
/* The build strip over the 3D scene, in the view's own style where the
 * classic view has its slice of the classic frame: each build item on a dark
 * see-through plate of its own, at the rect the layout gives the item, with a
 * picture of it the 3D view drew from its own models. The selected item's
 * plate is lighter and edged in the builder marker's yellow, with a bar of
 * the same yellow beside it where the classic strip has its dot, and the item
 * under the pointer is lighter and edged in white. Everything is drawn at the
 * strip's opacity, which follows its transparency setting and the fade under
 * the pointer as the classic strip's does. Nothing is drawn when the last
 * frame drew the classic slice. overStrip is the pointer over the scene and
 * not over another window. */
static bool overviewHudRectHit(ImVec2 mouse, float originX, float originY,
                               float x, float y, float w, float h);
static void view3dBuildStrip(const OverviewHudLayout *hud, float rx, float ry,
                             bool overStrip) {
    SDL_Texture *pic[SDL3DRAW_BUILD_ITEMS];
    float alpha = 1.0f;
    int selected = -1;
    if (hud == nullptr || !sdl3DrawGetScene3dBuildStrip(pic, &alpha, &selected)) {
        return;
    }
    auto faded = [alpha](int r, int g, int b, int a) {
        return IM_COL32(r, g, b, (int)((float)a * alpha + 0.5f));
    };
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 mouse = ImGui::GetMousePos();
    /* The gap between two plates, and their corners, grow with the strip. */
    float inset = SDL_floorf(hud->scale + 0.5f);
    if (inset < 1.0f) inset = 1.0f;
    float rounding = 4.0f * hud->scale;
    float edge = hud->scale > 1.0f ? 1.5f * hud->scale : 1.5f;
    int picAlpha = (int)(255.0f * alpha + 0.5f);
    for (int i = 0; i < SDL3DRAW_BUILD_ITEMS; i++) {
        float ix = 0.0f, iy = 0.0f, iw = 0.0f, ih = 0.0f;
        if (!overviewHudBuildItemRect(hud, i, &ix, &iy, &iw, &ih)) break;
        ImVec2 lo(rx + ix + inset, ry + iy + inset);
        ImVec2 hi(rx + ix + iw - inset, ry + iy + ih - inset);
        bool on = i == selected;
        bool over = overStrip && overviewHudRectHit(mouse, rx, ry, ix, iy, iw, ih);
        ImU32 fill = on   ? faded(40, 52, 68, 220)
                   : over ? faded(28, 36, 48, 200)
                          : faded(12, 16, 22, 170);
        dl->AddRectFilled(lo, hi, fill, rounding);
        if (pic[i] != nullptr) {
            float pw = 0.0f, ph = 0.0f;
            SDL_GetTextureSize(pic[i], &pw, &ph);
            ImVec2 at(SDL_floorf((lo.x + hi.x - pw) * 0.5f),
                      SDL_floorf((lo.y + hi.y - ph) * 0.5f));
            /* Premultiplied, so the opacity goes on all four channels. */
            dl->AddImage((ImTextureID)pic[i], at, ImVec2(at.x + pw, at.y + ph),
                         ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                         IM_COL32(picAlpha, picAlpha, picAlpha, picAlpha));
        }
        ImU32 line = on   ? faded(255, 236, 120, 240)
                   : over ? faded(235, 240, 245, 220)
                          : faded(200, 210, 220, 110);
        /* Thickness then flags, the order since ImGui 1.92.8; the old
         * stroke position, since 1.93 would draw a thick outline wholly
         * inside the rectangle. */
        dl->AddRect(lo, hi, line, rounding, on || over ? edge : 1.0f,
                    ImDrawFlags_StrokeLegacy);
        if (on) {
            /* In the strip's margin left of the item, where the classic
               strip lights its dot. */
            float left = rx + hud->buildX + inset;
            float right = rx + ix - inset;
            float barW = SDL_floorf(3.0f * hud->scale + 0.5f);
            if (barW < 2.0f) barW = 2.0f;
            if (right - left >= barW) {
                float bx = SDL_floorf((left + right - barW) * 0.5f);
                float bh = (hi.y - lo.y) * 0.5f;
                float by = SDL_floorf((lo.y + hi.y - bh) * 0.5f);
                dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + barW, by + bh),
                                  faded(255, 236, 120, 240), barW * 0.5f);
            }
        }
    }
}

/* The 3D view's share of the in-window frame's input and overlay, in the
 * place the full screen map's pan, zoom and readout have. onMap is the
 * pointer over the scene and not over a HUD panel or another window. The
 * scene was drawn at (rx, ry), rw x rh. The corner map's top left corner goes
 * at (insetLeft, insetTop), insetSize pixels a side; a size of 0 leaves it
 * out. */
/* The square the pointer chose in the 3D view, kept as the classic view
   keeps its own (cursorFollowView in cursor.c): moving the mouse picks the
   square under it, and that square stays the choice, with the pointer carried
   along to stay on it, while the tank drives or turns and the picture moves
   under a resting hand. A click then builds where the player pointed and not
   on whatever has slid under the pointer since.

   Only the hand moving the mouse changes the choice. A turn of the camera
   may take the square out of the picture, behind the camera, or under a
   panel or the corner map: the pointer is then left where it is and is not
   carried there, the square stays the choice, and a click still builds on
   it, so a pillbox put down as cover can be mended while driving or turning
   away from it. The pointer goes back onto the square when it can be
   reached again. */
#define VIEW3D_LATCH_WARPS 4
static struct {
    bool   on;             /* a square is chosen */
    int    x, y;           /* the chosen square */
    float  offX, offY;     /* where on the picture the pointer sat, from the
                              middle of the square as the picture had it */
    /* Where the pointer was last carried to, newest first: its report comes
       back a frame or two later and is not the player moving the mouse. */
    ImVec2 warp[VIEW3D_LATCH_WARPS];
    int    warps;
    /* The corner map as it is drawn this frame, as left, top, right and
       bottom from the scene's corner, all 0 for none: the pointer is not
       carried onto it. */
    float  inset[4];
} s_view3dLatch;

static void view3dLatchForget(void) {
    s_view3dLatch.on = false;
    s_view3dLatch.warps = 0;
}

/* The square a click in the 3D view builds at this frame, and which the
   view marks: see s_view3dLatch. usable is false when the pointer is not
   on the scene or there is nothing to point at. False for none. */
static bool view3dPointerSquare(Scene3dView *view, bool usable, float rx,
                                float ry, float rw, float rh, int *mapX,
                                int *mapY) {
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 mouse = io.MousePos;
    SDL_Window *win = sdl3DrawGetWindow();
    bool moved = io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f;
    if (moved) {
        for (int i = 0; i < s_view3dLatch.warps; i++) {
            if (SDL_fabsf(mouse.x - s_view3dLatch.warp[i].x) <= 1.0f &&
                SDL_fabsf(mouse.y - s_view3dLatch.warp[i].y) <= 1.0f) {
                moved = false;
                break;
            }
        }
    }
    if (!usable) {
        if (moved) view3dLatchForget();
        return false;
    }
    /* Where the pointer cannot be carried the square under it is read
       afresh every frame, as it always was: a choice that stayed put while
       the pointer did not would build where the pointer is not. */
    bool carries = win != nullptr && cursorWarpWorks() && !uiModeIsTablet();
    if (!carries) {
        view3dLatchForget();
        return scene3dViewPickSquare(view, mouse.x - rx, mouse.y - ry, mapX,
                                     mapY);
    }
    /* A look round moves the mouse to turn the camera, which is not
       pointing at anything: the choice stays as it was. */
    if (scene3dViewLookHeld(view)) {
        if (!s_view3dLatch.on) return false;
        *mapX = s_view3dLatch.x;
        *mapY = s_view3dLatch.y;
        return true;
    }
    if (moved || !s_view3dLatch.on) {
        int x = 0, y = 0;
        float sx = 0.0f, sy = 0.0f;
        s_view3dLatch.warps = 0;
        s_view3dLatch.on = scene3dViewPickSquare(view, mouse.x - rx,
                                                 mouse.y - ry, &x, &y);
        if (!s_view3dLatch.on) return false;
        s_view3dLatch.x = x;
        s_view3dLatch.y = y;
        s_view3dLatch.offX = s_view3dLatch.offY = 0.0f;
        if (scene3dViewProject(view, (float)x + 0.5f, (float)y + 0.5f, 0.0f,
                               &sx, &sy)) {
            s_view3dLatch.offX = mouse.x - rx - sx;
            s_view3dLatch.offY = mouse.y - ry - sy;
        }
        *mapX = x;
        *mapY = y;
        return true;
    }
    if (!s_view3dLatch.on) return false;

    /* A resting hand: the pointer goes where the square now is. */
    float sx = 0.0f, sy = 0.0f;
    bool inFront = scene3dViewProject(view, (float)s_view3dLatch.x + 0.5f,
                                      (float)s_view3dLatch.y + 0.5f, 0.0f, &sx,
                                      &sy);
    float px = sx + s_view3dLatch.offX, py = sy + s_view3dLatch.offY;
    if (inFront) {
        /* The same place on the square while that still shows the square;
           as the picture turns it may not, and the middle of it does. */
        int x = 0, y = 0;
        if (!scene3dViewPickSquare(view, px, py, &x, &y) ||
            x != s_view3dLatch.x || y != s_view3dLatch.y) {
            px = sx;
            py = sy;
            s_view3dLatch.offX = s_view3dLatch.offY = 0.0f;
        }
    }
    /* Out of the picture, behind the camera, or under a panel or the corner
       map: the pointer cannot go there, and stays where it is. The square
       is still the choice. */
    const float *in = s_view3dLatch.inset;
    if (!inFront || px < 0.0f || py < 0.0f || px >= rw || py >= rh ||
        view3dUnderPanel(px, py, VIEW3D_PANEL_BUILD, VIEW3D_PANEL_NEWSWIRE) ||
        (in[2] > in[0] && px >= in[0] && px <= in[2] && py >= in[1] &&
         py <= in[3])) {
        *mapX = s_view3dLatch.x;
        *mapY = s_view3dLatch.y;
        return true;
    }
    /* Not while the smart-ping pie is open, which picks its wedge from
       where the pointer is, nor in a window the player is not using. */
    bool allow = !pingOverlayIsMenuOpen() && SDL_GetMouseFocus() == win &&
                 (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) != 0;
    ImVec2 to(rx + px, ry + py);
    if (allow && (SDL_fabsf(to.x - mouse.x) >= 1.0f ||
                  SDL_fabsf(to.y - mouse.y) >= 1.0f)) {
        float wx = to.x, wy = to.y;
        SDL_RenderCoordinatesToWindow(s_renderer ? s_renderer
                                                 : sdl3DrawGetRenderer(),
                                      to.x, to.y, &wx, &wy);
        for (int i = VIEW3D_LATCH_WARPS - 1; i > 0; i--) {
            s_view3dLatch.warp[i] = s_view3dLatch.warp[i - 1];
        }
        s_view3dLatch.warp[0] = to;
        if (s_view3dLatch.warps < VIEW3D_LATCH_WARPS) s_view3dLatch.warps++;
        SDL_WarpMouseInWindow(win, wx, wy);
        inputSourceNoteCursorWarp();
    }
    *mapX = s_view3dLatch.x;
    *mapY = s_view3dLatch.y;
    return true;
}

/* A binding read on its edge: true on the frame it goes down, so one press
   is one step however long it is held. was keeps the last frame's state, so
   every binding asked about is asked every frame. */
static bool view3dKeyPressed(int scancode, bool *was) {
    bool down = view3dKeyDown(scancode);
    bool pressed = down && !*was;
    *was = down;
    return pressed;
}

/* The camera readout, kept as the full screen map keeps its own: up for a
   moment after the zoom or the following changes, and when the view comes
   up, then faded out. A change of one kind while the other is showing
   shows both. */
#define VIEW3D_NOTICE_HOLD_MS 2000
#define VIEW3D_NOTICE_FADE_MS 400
enum { VIEW3D_NOTICE_ALL = 0, VIEW3D_NOTICE_ZOOM, VIEW3D_NOTICE_FOLLOW };

static float view3dCameraNoticeAlpha(Uint64 now) {
    if (s_view3dCam.noticeTick == 0) return -1.0f;
    Uint64 elapsed = now - s_view3dCam.noticeTick;
    if (elapsed < VIEW3D_NOTICE_HOLD_MS) return 1.0f;
    elapsed -= VIEW3D_NOTICE_HOLD_MS;
    if (elapsed >= VIEW3D_NOTICE_FADE_MS) return -1.0f;
    return 1.0f - (float)elapsed / (float)VIEW3D_NOTICE_FADE_MS;
}

static void view3dCameraNoticeStart(int kind) {
    Uint64 now = SDL_GetTicks();
    if (now == 0) now = 1;
    if (view3dCameraNoticeAlpha(now) > 0.0f && s_view3dCam.noticeKind != kind) {
        kind = VIEW3D_NOTICE_ALL;
    }
    s_view3dCam.noticeTick = now;
    s_view3dCam.noticeKind = kind;
}

/* The readout at (x, y), in the full screen map's words and style: the zoom,
   and following or free with the follow key to press. */
static void view3dCameraNotice(ImDrawList *dl, const keyItems *keys, float x,
                               float y) {
    float alpha = view3dCameraNoticeAlpha(SDL_GetTicks());
    /* Kept to the classic view's squares the camera has no zoom and no
       following of its own to tell of. */
    if (alpha <= 0.0f || view3dKeptToWindow()) {
        s_view3dCam.noticeTick = 0;
        return;
    }
    bool following = !(s_view3dCam.inItemView ? s_view3dCam.freeAfterItem
                                              : s_view3dCam.free);
    char follow[96];
    if (following) {
        SDL_strlcpy(follow, langGetText(STR_OVERVIEW_FOLLOWING), sizeof(follow));
    } else {
        int sc = keys->kiOverviewFollow;
        const char *name = nullptr;
        if (sc > 0 && sc < SDL_SCANCODE_COUNT && !uiShouldUseControllerMode()) {
            name = SDL_GetScancodeName((SDL_Scancode)sc);
        }
        if (name == nullptr || name[0] == '\0') {
            SDL_strlcpy(follow, langGetText(STR_OVERVIEW_FREE), sizeof(follow));
        } else {
            MessageArgs args = {};
            SDL_strlcpy(args.string1, name, sizeof(args.string1));
            SDL_strlcpy(follow, langGetTextFmt(STR_OVERVIEW_FREE_HINT, &args),
                        sizeof(follow));
        }
    }
    /* The zoom as how much nearer than the rig the camera is drawn. */
    double zoom = 1.0 / (double)scene3dCameraZoomAllowed(gameFrontView3dZoom,
                                                         gameFrontView3dSlide);
    char text[128];
    switch (s_view3dCam.noticeKind) {
    case VIEW3D_NOTICE_ZOOM:
        SDL_snprintf(text, sizeof(text), "%gx", zoom);
        break;
    case VIEW3D_NOTICE_FOLLOW:
        SDL_strlcpy(text, follow, sizeof(text));
        break;
    default:
        SDL_snprintf(text, sizeof(text), "%gx - %s", zoom, follow);
        break;
    }
    const float pad = 4.0f;
    ImVec2 size = ImGui::CalcTextSize(text);
    ImVec2 lo(x, y), hi(x + size.x + pad * 2.0f, y + size.y + pad * 2.0f);
    dl->AddRectFilled(lo, hi, IM_COL32(0, 0, 0, (int)(160.0f * alpha)));
    dl->AddText(ImVec2(lo.x + pad, lo.y + pad),
                IM_COL32(230, 230, 230, (int)(255.0f * alpha)), text);
}

/* How long the way back to the tank takes, in seconds. */
#define VIEW3D_RETURN_S   0.45f

/* What the player's hands do to the 3D camera, through the 3D view's free
   camera (scene3d_freecam.h): a right drag looks round rather than turning
   the camera, the tilt keys tilt it at the rate the other views share, and
   the arrows and the scroll keys move it along the ground as many squares a
   second as the scroll keys move the classic view, at any height or zoom.
   Under an overview window placed from the classic view it goes no further
   from the tank than that view scrolls (view3dHoldToWindow). The wheel and
   the zoom keys step the zoom rungs as in every other 3D view. */
static const Scene3dFreeCamRules *view3dRules(void) {
    static Scene3dFreeCamRules r;
    static bool made = false;
    if (!made) {
        scene3dFreeCamRulesInit(&r);
        r.turnPerPx  = 0.0f;
        r.lookPerPx  = VIEW3D_LOOK_PER_PIXEL;
        r.keyPanPx   = 0.0f;
        r.mapSize    = (float)MAP_ARRAY_SIZE;
        r.windowSquares = (float)MAIN_SCREEN_SIZE_X;
        made = true;
    }
    /* Smooth Scrolling can be changed in a game. */
    r.keyPanSquares = inputScrollKeySquaresPerSecond();
    return &r;
}

/* The camera comes off the tank where it is looking now, facing the way it
   faces now: its place off the tank is the point it looks at
   (scene3dCameraSetOffTank). */
static void view3dCameraLetGo(const Scene3dView *view) {
    const Scene3dCamera *cam = scene3dViewCamera(view);
    float at[3];
    scene3dCameraLookedAt(cam, at);
    s_view3dCam.free      = true;
    s_view3dCam.returning = false;
    s_view3dCam.x         = at[0];
    s_view3dCam.y         = at[2];
    s_view3dCam.heading   = cam->followYaw;
}

/* The camera goes back to following the tank: over a moment from where it
   is, for a tank that is there to go back to, and at once for one that is
   not, which leaves it where it is until the tank comes back. */
static void view3dCameraBack(bool alive) {
    if (alive && s_view3dCam.free) {
        s_view3dCam.returning = true;
        s_view3dCam.fromX     = s_view3dCam.x;
        s_view3dCam.fromY     = s_view3dCam.y;
        s_view3dCam.returnT   = 0.0f;
    }
    s_view3dCam.free = false;
}

/* The 3D camera's keys, in the full screen map's terms: the arrows and the
   scroll keys move it over the map and leave the tank behind, and Home and
   the map's follow key bring it back. Then tells the view where to look.

   The arrows count only where no in-game binding has them, and neither
   moves the camera in an item view, where the scroll keys step between
   pillboxes, bases or allies. Unlike the full screen map, the scroll keys
   move it under an overview window placed from the classic view too: the 3D
   view places that window itself, so the classic scroll they would
   otherwise go to can do nothing with them (overviewOwnsScrollKeys in
   input.c). There the camera goes as far from the tank as that scroll would
   take the classic view and no further, and the window goes with it
   (view3dHoldToWindow).
   Up moves the camera away from itself along the ground and left and right
   across the picture, whichever way it faces, as many squares a second as
   the scroll keys move the classic view, at any height or zoom.

   An item view has the camera while it lasts, as before; a camera moved off
   the tank before it goes back there after. A death leaves a moved camera
   where it is; the tank coming back brings it back to the tank. A look round
   let go stays while the camera is off the tank, and goes back as the camera
   returns to it. */
static void view3dMoveCamera(ClientSim *cs, Scene3dView *view,
                             const keyItems *keys, bool keysFree) {
    ImGuiIO &io = ImGui::GetIO();
    bool alive = false, inItem = false;
    bool haveTank = false;
    float tankX = 0.0f, tankY = 0.0f;
    if (cs != nullptr) {
        clientMutexWaitFor();
        alive = clientSimIsMyTankAlive(cs);
        inItem = clientSimIsInItemView(cs);
        haveTank = alive && clientSimGetMyTankMapPosF(cs, &tankX, &tankY);
        clientMutexRelease();
    }
    bool followingBefore = !(s_view3dCam.inItemView ? s_view3dCam.freeAfterItem
                                                    : s_view3dCam.free);

    /* Home is the map's own key, given up to any in-game binding that has
       it; the follow key is a binding of its own. Both read every frame. */
    bool homeDown = !keyIsClaimedByGame(keys, SDL_SCANCODE_HOME) &&
                    view3dKeyDown(SDL_SCANCODE_HOME);
    bool home = homeDown && !s_view3dCam.homeWas;
    s_view3dCam.homeWas = homeDown;
    bool follow = view3dKeyPressed(keys->kiOverviewFollow, &s_view3dCam.followWas);

    if (inItem && !s_view3dCam.inItemView) {
        s_view3dCam.freeAfterItem = s_view3dCam.free;
        s_view3dCam.free = false;
        s_view3dCam.returning = false;
    } else if (!inItem && s_view3dCam.inItemView) {
        s_view3dCam.free = s_view3dCam.freeAfterItem;
    }
    s_view3dCam.inItemView = inItem;

    if (s_view3dCam.aliveKnown && alive && !s_view3dCam.wasAlive &&
        s_view3dCam.free) {
        view3dCameraBack(true);
    }
    s_view3dCam.aliveKnown = true;
    s_view3dCam.wasAlive = alive;

    if (keysFree && (home || follow)) {
        if (inItem) {
            s_view3dCam.freeAfterItem = home ? false : !s_view3dCam.freeAfterItem;
        } else if (s_view3dCam.free) {
            /* Home does nothing for a dead tank, as on the map. */
            if (follow || alive) view3dCameraBack(alive);
        } else if (follow) {
            view3dCameraLetGo(view);
        }
    }

    float across = 0.0f, ahead = 0.0f;
    if (keysFree && !inItem) {
        auto arrow = [keys](int sc) {
            return !keyIsClaimedByGame(keys, sc) && view3dKeyDown(sc);
        };
        if (arrow(SDL_SCANCODE_LEFT)  || view3dKeyDown(keys->kiScrollLeft))  across -= 1.0f;
        if (arrow(SDL_SCANCODE_RIGHT) || view3dKeyDown(keys->kiScrollRight)) across += 1.0f;
        if (arrow(SDL_SCANCODE_UP)    || view3dKeyDown(keys->kiScrollUp))    ahead  += 1.0f;
        if (arrow(SDL_SCANCODE_DOWN)  || view3dKeyDown(keys->kiScrollDown))  ahead  -= 1.0f;
    }
    if (across != 0.0f || ahead != 0.0f) {
        if (!s_view3dCam.free) view3dCameraLetGo(view);
        const Scene3dCamera *cam = scene3dViewCamera(view);
        Scene3dFreeCamInput in = {};
        in.dt = io.DeltaTime;
        in.panAcross = across;
        in.panAhead = ahead;
        Scene3dFreeCam moved = {};
        moved.x = s_view3dCam.x;
        moved.y = s_view3dCam.y;
        /* Kept on the map, as the full screen map's centre is. */
        scene3dFreeCamKeyMove(&moved, view3dRules(), &in, cam->yaw,
                              scene3dCameraGroundSpan(cam));
        s_view3dCam.x = moved.x;
        s_view3dCam.y = moved.y;
    }
    if (cs != nullptr && haveTank && !inItem) {
        clientMutexWaitFor();
        view3dHoldToWindow(cs, tankX, tankY);
        clientMutexRelease();
    }

    if (s_view3dCam.returning && !inItem && haveTank) {
        s_view3dCam.returnT += io.DeltaTime / VIEW3D_RETURN_S;
        if (s_view3dCam.returnT >= 1.0f) s_view3dCam.returning = false;
    } else {
        s_view3dCam.returning = false;
    }

    if (inItem) {
        scene3dViewSetFocusFirst(view, false);
        scene3dViewClearFocus(view);
        scene3dViewLookKeep(view, false);
        scene3dViewSetOffTank(view, false);
    } else if (s_view3dCam.free) {
        /* Tilt and zoom turn the camera about the point it looks at, and it
           keeps its facing at every slide. */
        scene3dViewSetOffTank(view, true);
        scene3dViewSetFocus(view, s_view3dCam.x, s_view3dCam.y,
                            s_view3dCam.heading);
        scene3dViewSetFocusFirst(view, true);
        scene3dViewLookKeep(view, true);
    } else if (s_view3dCam.returning) {
        /* Eased in and out along the way, to the tank where it is now. */
        float t = s_view3dCam.returnT;
        float e = t * t * (3.0f - 2.0f * t);
        scene3dViewSetFocus(view,
                            s_view3dCam.fromX + (tankX - s_view3dCam.fromX) * e,
                            s_view3dCam.fromY + (tankY - s_view3dCam.fromY) * e,
                            s_view3dCam.heading);
        scene3dViewSetFocusFirst(view, true);
        scene3dViewLookKeep(view, false);
        scene3dViewSetOffTank(view, false);
    } else {
        scene3dViewSetFocusFirst(view, false);
        scene3dViewClearFocus(view);
        scene3dViewLookKeep(view, false);
        scene3dViewSetOffTank(view, false);
    }

    bool followingAfter = !(s_view3dCam.inItemView ? s_view3dCam.freeAfterItem
                                                   : s_view3dCam.free);
    if (followingAfter != followingBefore) {
        view3dCameraNoticeStart(VIEW3D_NOTICE_FOLLOW);
    }
}

/* Kept to the classic view's squares: the camera follows the tank, as far as
   anything follows it, and is not off it, turned or looked round with; the
   arrows and scroll keys are the classic scroll's (overviewOwnsScrollKeys in
   input.c). A camera moved off the tank before is brought back, and a look
   round held is let go. The view itself puts the camera over the window. */
static void view3dKeptCamera(Scene3dView *view) {
    s_view3dCam.free = false;
    s_view3dCam.returning = false;
    s_view3dCam.freeAfterItem = false;
    scene3dViewSetFocusFirst(view, false);
    scene3dViewClearFocus(view);
    scene3dViewLookKeep(view, false);
    scene3dViewSetOffTank(view, false);
    if (scene3dViewLookHeld(view)) scene3dViewLookHold(view, false);
}

/* Whether the wheel zooms this instant: while the map's zoom key is held, or
   always when it is unbound, as over the full screen map
   (overviewWheelZooms). A modifier is read through the mod state, for the
   reason given there. */
static bool view3dWheelZooms(const keyItems *keys) {
    int sc = keys->kiOverviewZoom;
    if (sc <= 0) return true;
    if (sc >= SDL_SCANCODE_COUNT) return false;
    SDL_Keymod mask = SDL_KMOD_NONE;
    switch (sc) {
    case SDL_SCANCODE_LCTRL:  case SDL_SCANCODE_RCTRL:  mask = SDL_KMOD_CTRL;  break;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: mask = SDL_KMOD_SHIFT; break;
    case SDL_SCANCODE_LALT:   case SDL_SCANCODE_RALT:   mask = SDL_KMOD_ALT;   break;
    case SDL_SCANCODE_LGUI:   case SDL_SCANCODE_RGUI:   mask = SDL_KMOD_GUI;   break;
    default: break;
    }
    if (mask != SDL_KMOD_NONE) return (SDL_GetModState() & mask) != 0;
    return view3dKeyDown(sc);
}

/* The wheel and the map's zoom keys over the 3D scene, as over the full
   screen map: the wheel zooms while the map's zoom key is held, or always
   with that key unbound, and moves the gunsight otherwise; the zoom in and
   zoom out keys step it a rung a press. Not while the ping pie is open, as
   the map's zoom is not: the camera must not move under the ground the pie
   is pointing at. The keys are read every frame, so a press made while a
   text box had the keyboard is not kept. How many rungs nearer the camera
   is asked to go, further for a negative count. */
static int view3dZoomInput(ClientSim *cs, const keyItems *keys, bool onMap,
                           bool keysFree) {
    ImGuiIO &io = ImGui::GetIO();
    int zoomSteps = 0;
    if (onMap && io.MouseWheel != 0.0f && !pingOverlayIsMenuOpen()) {
        int steps = (io.MouseWheel > 0.0f) ? 1 : -1;
        if (view3dWheelZooms(keys)) {
            zoomSteps += steps;
        } else if (cs != nullptr && clientSimGetNetStatus(cs) == netRunning) {
            inputBumpGunsight(steps);
        }
    }
    bool zoomIn  = view3dKeyPressed(keys->kiOverviewZoomIn,  &s_view3dCam.zoomInWas);
    bool zoomOut = view3dKeyPressed(keys->kiOverviewZoomOut, &s_view3dCam.zoomOutWas);
    if (keysFree) {
        if (zoomIn)  zoomSteps++;
        if (zoomOut) zoomSteps--;
    }
    return zoomSteps;
}

/* ---- The change to the full screen map and back (s_view3dMap) ---- */

static void view3dMapForget(void) {
    scene3dHandoverInit(&s_view3dMap.h);
    s_view3dMap.haveMapCamera = false;
    s_view3dMap.mapHadInput = false;
    sdl3DrawSetScene3dHandover(nullptr);
    overviewViewSetZoomStop(sdl3DrawOverviewInWindowView(), -1);
}

/* Once a frame while the 3D view is up (shown) or not: moves the change on
   and tells the drawing where it is. Back at the 3D view, the map's camera
   goes back to where the player had it before. */
static void view3dMapFrame(bool shown) {
    Scene3dHandover *h = &s_view3dMap.h;
    if (!shown) {
        if (scene3dHandoverActive(h) || s_view3dMap.haveMapCamera) {
            view3dMapForget();
        }
        return;
    }
    scene3dHandoverStep(h, ImGui::GetIO().DeltaTime);
    OverviewView *map = sdl3DrawOverviewInWindowView();
    bool active = scene3dHandoverActive(h);
    if (!active && s_view3dMap.haveMapCamera) {
        if (map != nullptr) *overviewViewCamera(map) = s_view3dMap.mapCamera;
        s_view3dMap.haveMapCamera = false;
    }
    sdl3DrawSetScene3dHandover(h);
    overviewViewSetZoomStop(map, active ? s_view3dMap.mapRung : -1);
}

/* Sets off for the map. From the 3D view the map's camera is made ready
   first: at the zoom the change lands on, looking where the 3D camera looks,
   and following the tank if the 3D camera follows it. The scene is rw x rh
   pixels. */
static void view3dMapOut(float rw, float rh) {
    Scene3dHandover *h = &s_view3dMap.h;
    OverviewView *map = sdl3DrawOverviewInWindowView();
    Scene3dView *view = sdl3DrawScene3dView();
    if (map == nullptr || view == nullptr || rw < 1.0f || rh < 1.0f) return;
    if (!scene3dHandoverActive(h)) {
        OverviewCamera *oc = overviewViewCamera(map);
        s_view3dMap.mapCamera = *oc;
        s_view3dMap.haveMapCamera = true;
        float ladder[16];
        int count = overviewCameraZoomCount();
        if (count > 16) count = 16;
        OverviewCamera rung = *oc;
        for (int i = 0; i < count; i++) {
            rung.zoomIndex = i;
            ladder[i] = overviewCameraZoomScale(&rung);
        }
        /* The furthest the 3D camera goes is its furthest zoom rung, which
           is a view's zoom of one over it. */
        s_view3dMap.mapRung = scene3dHandoverLanding(
            ladder, count, (float)OVERVIEW_TILE_PX, rw, rh,
            1.0f / scene3dCameraZoomRung(0));
        float at[3];
        scene3dCameraLookedAt(scene3dViewCamera(view), at);
        oc->zoomIndex = s_view3dMap.mapRung;
        oc->scrolling = false;
        oc->cx = at[0];
        oc->cy = at[2];
        oc->follow = !(s_view3dCam.inItemView ? s_view3dCam.freeAfterItem
                                              : s_view3dCam.free);
    }
    scene3dHandoverToMap(h);
}

/* The pointer carried to a place in the window, as the 3D view's chosen
   square carries it (view3dPointerSquare), where that can be done. */
static void view3dMapWarp(ImVec2 to) {
    SDL_Window *win = sdl3DrawGetWindow();
    if (win == nullptr || !cursorWarpWorks() || uiModeIsTablet() ||
        pingOverlayIsMenuOpen() || SDL_GetMouseFocus() != win ||
        (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) == 0) {
        return;
    }
    float wx = to.x, wy = to.y;
    SDL_RenderCoordinatesToWindow(s_renderer ? s_renderer : sdl3DrawGetRenderer(),
                                  to.x, to.y, &wx, &wy);
    SDL_WarpMouseInWindow(win, wx, wy);
    inputSourceNoteCursorWarp();
}

/* The pointer and the keys go from one view to the other, at the start of
   the fade one way and at its end the other, with the two pictures lying
   square on square. The square a click builds on stays the one the player
   chose: going to the map the pointer is put on the 3D view's chosen square
   where the map has it, if it is not on it already, and coming back the
   square under the pointer on the map becomes the 3D view's choice, which it
   then carries the pointer along with as the camera turns back. Coming back
   the 3D camera also follows the tank, or stays over the ground the map was
   left on, as the map's camera did. The scene is at (rx, ry), rw x rh. */
static void view3dMapPassInput(bool toMap, float rx, float ry, float rw,
                               float rh) {
    OverviewView *map = sdl3DrawOverviewInWindowView();
    Scene3dView *view = sdl3DrawScene3dView();
    if (map == nullptr) return;
    OverviewCamera *oc = overviewViewCamera(map);
    ImVec2 mouse = ImGui::GetIO().MousePos;
    int w = (int)rw, h = (int)rh;
    float squarePx = (float)OVERVIEW_TILE_PX * overviewCameraZoomScale(oc);
    int mx = 0, my = 0;
    bool onMap = mouse.x >= rx && mouse.y >= ry && mouse.x < rx + rw &&
                 mouse.y < ry + rh &&
                 overviewCameraScreenToWorld(oc, w, h, mouse.x - rx,
                                             mouse.y - ry, &mx, &my);
    if (toMap) {
        sdl3DrawSetScene3dHoverSquare(-1, -1);
        overviewViewShowCameraNotice(map);
        if (s_view3dLatch.on &&
            !(onMap && mx == s_view3dLatch.x && my == s_view3dLatch.y)) {
            /* The same place on the square, kept inside it. */
            float offX = SDL_clamp(s_view3dLatch.offX / squarePx, -0.4f, 0.4f);
            float offY = SDL_clamp(s_view3dLatch.offY / squarePx, -0.4f, 0.4f);
            float sx = 0.0f, sy = 0.0f;
            overviewCameraWorldToScreen(oc, w, h,
                                        (float)s_view3dLatch.x + 0.5f + offX,
                                        (float)s_view3dLatch.y + 0.5f + offY,
                                        &sx, &sy);
            if (sx >= 0.0f && sy >= 0.0f && sx < rw && sy < rh) {
                view3dMapWarp(ImVec2(rx + sx, ry + sy));
            }
        }
        view3dLatchForget();
        return;
    }
    view3dLatchForget();
    if (onMap) {
        float sx = 0.0f, sy = 0.0f;
        overviewCameraWorldToScreen(oc, w, h, (float)mx + 0.5f,
                                    (float)my + 0.5f, &sx, &sy);
        s_view3dLatch.on = true;
        s_view3dLatch.x = mx;
        s_view3dLatch.y = my;
        s_view3dLatch.offX = mouse.x - rx - sx;
        s_view3dLatch.offY = mouse.y - ry - sy;
    }
    if (view == nullptr || s_view3dCam.inItemView) return;
    if (oc->follow) {
        s_view3dCam.free = false;
        s_view3dCam.returning = false;
        scene3dViewSetFocusFirst(view, false);
        scene3dViewClearFocus(view);
        scene3dViewLookKeep(view, false);
        scene3dViewSetOffTank(view, false);
    } else {
        if (!s_view3dCam.free) {
            s_view3dCam.heading = scene3dViewCamera(view)->followYaw;
        }
        s_view3dCam.free = true;
        s_view3dCam.returning = false;
        s_view3dCam.x = oc->cx;
        s_view3dCam.y = oc->cy;
        scene3dViewSetOffTank(view, true);
        scene3dViewSetFocus(view, s_view3dCam.x, s_view3dCam.y,
                            s_view3dCam.heading);
        scene3dViewSetFocusFirst(view, true);
        scene3dViewLookKeep(view, true);
    }
}

/* The two slide bindings, the keys and the controller's, on their edge this
   frame: away from the ground (up) and towards it (down). Read every frame
   by whichever view has the keys, so a press is one step. */
static void view3dSlidePresses(const keyItems *keys, bool keysFree, bool *up,
                               bool *down) {
    bool keyUp   = view3dKeyPressed(keys->kiView3dSlideUp,   &s_view3dMap.slideUpWas);
    bool keyDown = view3dKeyPressed(keys->kiView3dSlideDown, &s_view3dMap.slideDownWas);
    int pad = inputGamepadGetView3dSlide();
    bool padUp   = pad > 0 && s_view3dMap.padSlideWas <= 0;
    bool padDown = pad < 0 && s_view3dMap.padSlideWas >= 0;
    s_view3dMap.padSlideWas = pad;
    *up   = (keysFree && keyUp) || padUp;
    *down = (keysFree && keyDown) || padDown;
}

/* The map's half of the change, before the map takes this frame's input:
   the slide bindings step its zoom, away from the ground out and towards it
   in, as the wheel and the zoom keys do, and one in from the zoom the change
   landed on goes back to the 3D view. */
static void view3dMapInputBefore(OverviewView *map, int w, int h,
                                 const keyItems *keys) {
    ImGuiIO &io = ImGui::GetIO();
    bool keysFree = !io.WantTextInput && !imguiKeySetupIsCapturingInGameKey();
    bool up = false, down = false;
    view3dSlidePresses(keys, keysFree, &up, &down);
    OverviewCamera *oc = overviewViewCamera(map);
    float midX = (float)w * 0.5f, midY = (float)h * 0.5f;
    if (up) {
        overviewCameraZoomAt(oc, w, h, midX, midY, -1);
        if (!scene3dHandoverTowardsMap(&s_view3dMap.h)) {
            scene3dHandoverToMap(&s_view3dMap.h);
        }
    }
    if (down) {
        if (oc->zoomIndex >= s_view3dMap.mapRung) {
            scene3dHandoverTo3d(&s_view3dMap.h);
        } else {
            overviewCameraZoomAt(oc, w, h, midX, midY, 1);
        }
    }
}

/* And after it: a zoom in from the zoom the change landed on, which the map
   left undone (overviewViewSetZoomStop), goes back to the 3D view, and a
   zoom out on the way back goes to the map again. */
static void view3dMapInputAfter(OverviewView *map, int zoomBefore) {
    if (overviewViewTakeZoomPast(map)) {
        scene3dHandoverTo3d(&s_view3dMap.h);
    } else if (overviewViewCamera(map)->zoomIndex < zoomBefore &&
               !scene3dHandoverTowardsMap(&s_view3dMap.h)) {
        scene3dHandoverToMap(&s_view3dMap.h);
    }
}

static void view3dInput(ClientSim *cs, bool onMap, float rx, float ry, float rw,
                        float rh, float insetLeft, float insetTop,
                        float insetSize, const float clear[4], float noteX,
                        float noteY) {
    ImGuiIO &io = ImGui::GetIO();
    Scene3dView *view = sdl3DrawScene3dView();
    Uint64 now = SDL_GetTicks();

    /* Photo mode has the scene and every hand on it: no corner map, no
       label, no panel, no square picked and nothing sent to the game. */
    if (photoSceneInput(cs, view, rx, ry, rw, rh)) {
        s_view3dInsetPx = 0;
        pingOverlaySetScene3dSurface(rx, ry, rw, rh, false, view, clear);
        view3dLatchForget();
        sdl3DrawSetScene3dHoverSquare(-1, -1);
        (void)onMap; (void)insetLeft; (void)insetTop; (void)insetSize;
        (void)noteX; (void)noteY; (void)now;
        return;
    }

    /* The corner map takes the pointer over it, ahead of everything below:
       its wheel zooms the map and not the camera, and its clicks and drags
       neither build nor look round. The next frame's picture is drawn at
       this size. */
    if (insetSize > 0.0f) {
        if (view3dInsetInput(rx, ry, insetLeft, insetTop, insetSize, rw,
                             rh)) {
            onMap = false;
        }
        s_view3dInsetPx = (int)insetSize;
    }

    keyItems keys;
    windowGetKeys(&keys);
    /* A text box or Key Setup learning a key has the keyboard. */
    bool keysFree = !io.WantTextInput && !imguiKeySetupIsCapturingInGameKey();

    float slide = gameFrontView3dSlide;
    int zoomSteps = view3dZoomInput(cs, &keys, onMap, keysFree);
    bool slideUp = false, slideDown = false;
    view3dSlidePresses(&keys, keysFree, &slideUp, &slideDown);
    /* Kept to the classic view's squares the camera is the window's: the
       tilt and zoom bindings, the wheel's zoom and the controller's tilt are
       read, so a press is not kept for later, and change nothing, and the
       player's own slide and zoom stay as they were for when the window
       goes. */
    const bool kept = view3dKeptToWindow();
    if (kept) {
        zoomSteps = 0;
        slideUp = slideDown = false;
    }
    Scene3dHandover *handover = &s_view3dMap.h;
    if (scene3dHandoverActive(handover)) {
        /* On the way to the map or back from it the camera is the change's,
           and the slide and the zoom stay as the player left them, for the
           way back: a step out goes on to the map and a step in comes back
           to the 3D view. */
        if (zoomSteps < 0 || slideUp) {
            view3dMapOut(rw, rh);
        } else if (zoomSteps > 0 || slideDown) {
            scene3dHandoverTo3d(handover);
        }
        zoomSteps = 0;
    }
    float zoom = gameFrontView3dZoom;
    if (!kept && !scene3dHandoverActive(handover)) {
        /* The held tilt keys and the controller's two slide bindings, and
           the zoom along the rungs, raising the camera past the furthest
           and handing over to the full screen map one step past that
           (scene3dFreeCamApply). */
        Scene3dFreeCamInput in = {};
        in.dt = io.DeltaTime;
        if (keysFree) {
            if (view3dKeyDown(keys.kiView3dSlideUp))   in.tiltKeys += 1.0f;
            if (view3dKeyDown(keys.kiView3dSlideDown)) in.tiltKeys -= 1.0f;
        }
        in.tiltKeys += (float)inputGamepadGetView3dSlide();
        in.zoomSteps = zoomSteps;
        in.tiltUpPress = slideUp;
        Scene3dFreeCam cam = {};
        cam.slide = slide;
        cam.zoom = zoom;
        /* In the classic window there is no full screen map to hand over
           to: the camera stops at its furthest, and the full screen key is
           the way to the map. */
        if ((scene3dFreeCamApply(&cam, view3dRules(), &in) &
             SCENE3D_FREECAM_ZOOM_PAST) &&
            !s_view3dClassic) {
            view3dMapOut(rw, rh);
        }
        slide = cam.slide;
        zoom = cam.zoom;
        /* A step that changes the picture puts up the readout. */
        if (scene3dCameraZoomAllowed(zoom, slide) !=
            scene3dCameraZoomAllowed(gameFrontView3dZoom, slide)) {
            view3dCameraNoticeStart(VIEW3D_NOTICE_ZOOM);
        }
    }
    if (slide != gameFrontView3dSlide || zoom != gameFrontView3dZoom) {
        gameFrontView3dSlide = slide;
        gameFrontView3dZoom  = zoom;
        s_view3dSlideSaveAt  = now + 1000;
    } else if (s_view3dSlideSaveAt != 0 && now >= s_view3dSlideSaveAt) {
        s_view3dSlideSaveAt = 0;
        gameFrontSaveCurrentPrefs();
    }

    if (view == nullptr) return;

    if (kept) {
        view3dKeptCamera(view);
    } else {
        view3dMoveCamera(cs, view, &keys, keysFree);
    }

    /* A look round: the right button held on the scene and dragged turns
       the camera, as a right drag pans the full screen map. It starts only
       on the scene, and then lasts until the button comes up wherever the
       pointer has gone by then. Let go, the camera goes back behind the tank
       while it follows the tank, and stays turned while it has been moved
       off it (view3dMoveCamera). A press that is a ping chord is the pie's:
       the pie takes it before ImGui does when it can open, and where it
       cannot it is not a look either. */
    if (onMap && !kept && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
        !pingOverlayIsMenuOpen()) {
        SDL_Keymod km = SDL_GetModState();
        int mods = 0;
        if (km & SDL_KMOD_CTRL)  mods |= PING_BIND_MOD_CTRL;
        if (km & SDL_KMOD_ALT)   mods |= PING_BIND_MOD_ALT;
        if (km & SDL_KMOD_SHIFT) mods |= PING_BIND_MOD_SHIFT;
        int code = pingBindingMouseCode(SDL_BUTTON_RIGHT);
        if (pingBindingMatchAny(keys.kiPing, PING_BIND_SLOTS, code, mods) < 0 &&
            pingBindingDirectKind(keys.kiPingDirect, PING_BIND_DIRECT_SLOTS,
                                  code, mods) < 0) {
            scene3dViewLookHold(view, true);
        }
    }
    if (scene3dViewLookHeld(view)) {
        /* Only once the press has become a drag, as ImGui counts one: a
           click, and the hand's tremble in it, turn nothing. */
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) &&
                !ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                float yaw = 0.0f, pitch = 0.0f;
                scene3dFreeCamLook(view3dRules(), io.MouseDelta.x,
                                   io.MouseDelta.y, &yaw, &pitch);
                scene3dViewLookBy(view, yaw, pitch);
            }
        } else {
            scene3dViewLookHold(view, false);
        }
    }

    int mx = -1, my = -1;
    /* No square is picked while the player waits to come back: there is no
       builder to send, and the picture is black with nothing to point at.
       The same holds before the first snapshot has made the player's tank,
       which clientSimIsMyTankAlive reads as not alive. */
    bool waiting = cs != nullptr && !clientSimIsMyTankAlive(cs);
    /* The start delay's countdown blacks the picture out, as the classic
       view's: nothing marks the scene under it. */
    const bool blackedOut = sdl3DrawScene3dBlackedOut();
    /* The 3D picture as the ping pie's map, recorded for the event hook that
       runs before ImGui, as the full screen map records its own. A chord
       opens a pie where a click would pick a square: on the scene, off the
       HUD panels and the corner map, and not while the picture is waiting
       for the player to come back. */
    pingOverlaySetScene3dSurface(rx, ry, rw, rh, onMap && !waiting, view,
                                 clear);
    if (waiting) view3dLatchForget();
    /* Where the corner map is, for the pointer not to be carried onto it. */
    SDL_zeroa(s_view3dLatch.inset);
    if (insetSize > 0.0f) {
        s_view3dLatch.inset[0] = insetLeft - rx;
        s_view3dLatch.inset[1] = insetTop - ry;
        s_view3dLatch.inset[2] = insetLeft - rx + insetSize;
        s_view3dLatch.inset[3] = insetTop - ry + insetSize;
    }
    bool picked = view3dPointerSquare(view, onMap && !waiting, rx, ry, rw, rh,
                                      &mx, &my);
    /* The square marked is the one a build goes to, read as the full screen
       map reads it (scene3dMarksBuildSquare): the controller's build cursor
       while cursor mode is on, the pointer's square, or with the pointer off
       the picture the target locked in, faint. Only marked here; how each
       square is chosen is the pointer's and the build cursor's own. */
    Scene3dBuildSquare buildSquare = {};
    bool buildShown = false;
    if (!waiting) {
        BYTE cursorX = 0, cursorY = 0, targetX = 0, targetY = 0;
        bool cursorMode = buildCursorGetTile(&cursorX, &cursorY);
        bool target = buildCursorGetTargetTile(&targetX, &targetY);
        buildShown = scene3dMarksBuildSquare(picked, mx, my, cursorMode,
                                             cursorX, cursorY, target,
                                             targetX, targetY, &buildSquare);
    }
    sdl3DrawSetScene3dHoverSquare(buildShown ? buildSquare.x : -1,
                                  buildShown ? buildSquare.y : -1);
    sdl3DrawSetScene3dHoverFaint(buildShown && buildSquare.faint);
    /* Moving the pointer over the scene drives the one shared build cursor,
       as moving it over the full screen map does, so build mode taken up from
       the keyboard starts where the pointer is. */
    if (picked && onMap && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
        buildCursorSetTile((BYTE)mx, (BYTE)my);
    }
    /* The same request the full screen map's click makes: the build action
       selected in the panel, at the square under the pointer. */
    if (picked && cs && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        clientMutexWaitFor();
        clientSimManMoveToMap(cs, (BYTE)mx, (BYTE)my,
                              clientSimGetCurrentBuildSelect(cs));
        clientMutexRelease();
        buildCursorSetTile((BYTE)mx, (BYTE)my);
        /* With a WINBOLO_DEBUG_UI script running, the square its click sent
           the builder to is printed, to be checked against the map. */
        if (debugSwitchGet("WINBOLO_DEBUG_UI") != nullptr) {
            fprintf(stderr, "debug click: builder sent to %d,%d\n", mx, my);
        }
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(ImVec2(rx, ry), ImVec2(rx + rw, ry + rh), true);
    if (!blackedOut) {
        /* The build square has a marker in the scene, which a
           wall or a forest in front of it hides. A faint outline over the
           picture keeps the square in sight there. */
        float corners[8];
        if (buildShown && scene3dViewHoverOutline(view, corners)) {
            ImVec2 pts[4];
            for (int i = 0; i < 4; i++) {
                pts[i] = ImVec2(rx + corners[i * 2], ry + corners[i * 2 + 1]);
            }
            /* Half as strong for a faint square, as the marker is. */
            dl->AddPolyline(pts, 4,
                            IM_COL32(255, 255, 255, buildSquare.faint ? 55 : 110),
                            ImDrawFlags_Closed, 1.5f);
        }
        /* The gunsight the same way: at long range it lies among trees or
           behind a wall as often as not. */
        float arms[16];
        if (scene3dViewGunsightOutline(view, arms)) {
            for (int i = 0; i < 4; i++) {
                dl->AddLine(ImVec2(rx + arms[i * 4], ry + arms[i * 4 + 1]),
                            ImVec2(rx + arms[i * 4 + 2], ry + arms[i * 4 + 3]),
                            IM_COL32(255, 255, 255, 120), 1.5f,
                            ImDrawFlags_StrokeLegacy);
            }
        }
    }
    {
        /* What the view lays the next frame's labels out with: the size of
           this font's text, and the panels and the corner map to keep
           clear of. */
        ImVec2 sample = ImGui::CalcTextSize("Mn0e");
        scene3dViewSetLabelMetrics(view, sample.x * 0.25f, sample.y);
        float avoid[VIEW3D_PANELS + 2][4];
        int avoidCount = 0;
        for (int i = 0; i < VIEW3D_PANELS; i++) {
            SDL_memcpy(avoid[avoidCount++], s_view3dPanel[i], sizeof(avoid[i]));
        }
        if (insetSize > 0.0f) {
            float *r = avoid[avoidCount++];
            r[0] = insetLeft - rx;
            r[1] = insetTop - ry;
            r[2] = insetLeft - rx + insetSize;
            r[3] = insetTop - ry + insetSize;
        }
        /* The base stock marks as the last frame drew them. */
        if (s_view3dStockShown) {
            SDL_memcpy(avoid[avoidCount++], s_view3dStockBox, sizeof(avoid[0]));
        }
        scene3dViewSetLabelAvoid(view, avoid, avoidCount);
    }
    int count = blackedOut ? 0 : scene3dViewLabelCount(view);
    const Scene3dViewLabel *labels = scene3dViewLabels(view);
    /* A label moved aside to make room has a thin line back to what it
       names. The lines go down first, so that none crosses a word. */
    for (int i = 0; i < count; i++) {
        const Scene3dViewLabel *l = &labels[i];
        if (!l->moved || view3dUnderPanel(l->ownerX, l->ownerY, VIEW3D_PANEL_BUILD,
                                          VIEW3D_PANEL_STATUS)) {
            continue;
        }
        ImVec2 a(rx + l->lineX0, ry + l->lineY0), b(rx + l->lineX1, ry + l->lineY1);
        dl->AddLine(a, b, IM_COL32(0, 0, 0, 150), 2.5f,
                    ImDrawFlags_StrokeLegacy);
        dl->AddLine(a, b, (l->kind == SCENE3D_LABEL_TANK)
                              ? IM_COL32(255, 255, 255, 200)
                              : IM_COL32(255, 240, 150, 200), 1.0f,
                    ImDrawFlags_StrokeLegacy);
    }
    for (int i = 0; i < count; i++) {
        const Scene3dViewLabel *l = &labels[i];
        /* The build strip and the status column are drawn over the scene and
           these words over them: a name or a number whose owner is under one
           would be left lying on the panel. */
        if (view3dUnderPanel(l->ownerX, l->ownerY, VIEW3D_PANEL_BUILD,
                             VIEW3D_PANEL_STATUS)) {
            continue;
        }
        ImU32 colour = (l->kind == SCENE3D_LABEL_TANK)
                           ? IM_COL32(255, 255, 255, 255)
                           : IM_COL32(255, 240, 150, 255);
        if (l->kind != SCENE3D_LABEL_TANK) {
            /* A pill's or a base's number sits on its own model, whose top
               is pale from above: a dark plate under it keeps it readable. */
            ImVec2 size = ImGui::CalcTextSize(l->text);
            float halfW = SDL_floorf(size.x * 0.5f) + 3.0f;
            float halfH = SDL_floorf(size.y * 0.5f);
            dl->AddRectFilled(ImVec2(rx + l->x - halfW, ry + l->y - halfH),
                              ImVec2(rx + l->x + halfW, ry + l->y + halfH),
                              IM_COL32(12, 16, 22, 170), 3.0f);
        }
        view3dText(dl, rx + l->x, ry + l->y, colour, l->text);
#if defined(WINBOLO_VOICE)
        if (l->kind == SCENE3D_LABEL_TANK) {
            view3dNameVoice(dl, rx + l->x, ry + l->y, l->text, l->playerNum);
        }
#endif
    }
    if (!blackedOut) {
        view3dHud(cs, dl, view, rx, ry, rw, rh, clear);
    }
    view3dHint(dl, rx, ry, rw, rh, clear);
    view3dCameraNotice(dl, &keys, noteX, noteY);
    if (insetSize > 0.0f) {
        view3dInsetDraw(dl, insetLeft, insetTop, insetSize,
                        scene3dViewCamera(view));
    }
    dl->PopClipRect();
}

/* ---- photo mode ----

   The 3D view's photo mode (scene3d_photo.h). The photo key (F8 unless Key
   Setup changes it), the View menu's Photo Mode and the pause menu's button
   put it up; the same key, Esc, or the controller's B or Start take it down.
   While it is up it has every key, button and stick, the game's interface is
   left out of the frame (the scene takes the whole window and only its own
   help line and notes are drawn over it), and F9 or the controller's A save
   the picture.

   In a game the player alone is in it pauses the game with the player's own
   pause, as the pause key does, and takes the camera off the tank to be
   flown round the still world; leaving puts the camera and the pause back
   as they were. In a game other players share it neither pauses the game
   nor moves the camera (SCENE3D_PHOTO_IN_NETWORK_GAME). */

/* How long a note (a picture saved, or why photo mode cannot be had) stays
   up. */
#define PHOTO_NOTE_MS 4000

enum {
    PHOTO_PAD_SAVE, PHOTO_PAD_HOME, PHOTO_PAD_LEAVE, PHOTO_PAD_HELP,
    PHOTO_PAD_BUTTONS
};

static struct {
    bool on;
    Scene3dPhotoKind kind;
    /* The player's pause was turned on by photo mode, to be turned off when
       it goes. */
    bool pausedIt;
    /* The camera as it was when photo mode came up, put back when it goes. */
    bool haveCamera;
    Scene3dCamera camera;
    Scene3dPhotoState cam;
    Scene3dPhotoLimits limits;
    bool helpHidden;
    bool markersHidden;
    /* Asked for from a menu, for the next frame. */
    bool enterAsked;
    /* The keys photo mode reads on their edge, as they stood last frame:
       the photo key (also read while photo mode is down), Esc, F9, Home, M
       and H; and the controller's buttons. */
    bool photoKeyWas, escWas, saveWas, homeWas, markersWas, helpWas;
    bool padWas[PHOTO_PAD_BUTTONS];
    /* The pointer, from the window's events, which photo mode keeps from
       ImGui and the game: the buttons held, where it last was, and what it
       did since the last frame. */
    bool leftDown, rightDown, havePointer;
    float pointerX, pointerY;
    float panX, panY, dragX, dragY, wheel;
    /* A picture on its way, and its file name for the note. */
    bool shotOnItsWay;
    /* Photo mode went this frame, after the scene had been drawn with its
       camera: the interface stays out of the frame that picture is in. */
    bool leftThisFrame;
    char shotPath[FILENAME_MAX];
    size_t shotNameAt;
    char note[FILENAME_MAX + 128];
    Uint64 noteUntil;
} s_photo;

static const char *photoKeyName(void) {
    keyItems keys;
    windowGetKeys(&keys);
    const char *name = keys.kiPhotoMode > 0
                           ? SDL_GetScancodeName((SDL_Scancode)keys.kiPhotoMode)
                           : "";
    return (name != nullptr && name[0] != '\0') ? name : nullptr;
}

static void photoNote(const char *text) {
    SDL_strlcpy(s_photo.note, text != nullptr ? text : "", sizeof(s_photo.note));
    s_photo.noteUntil = SDL_GetTicks() + PHOTO_NOTE_MS;
}

/* Where the game stands for photo mode. Takes the client lock. */
static Scene3dPhotoKind photoKindNow(ClientSim *cs, Scene3dPhotoWhy *why) {
    Scene3dPhotoPlace place = {};
    if (cs != nullptr) {
        place.gameRunning = clientSimIsRunning(cs) && !clientSimIsInLobby(cs);
        clientMutexWaitFor();
        place.haveTank = clientSimIsMyTankAlive(cs) && !clientSimIsSpectator(cs);
        clientMutexRelease();
        place.network = !clientSimIsSinglePlayer(cs);
        place.soloPauseAllowed = userPauseAllowed(cs);
    }
    place.view3dShown = view3dOffered() && s_view3dApplied &&
                        sdl3DrawIsScene3d() &&
                        sdl3DrawScene3dView() != nullptr &&
                        !scene3dHandoverActive(&s_view3dMap.h);
    return scene3dPhotoKindFor(&place, why);
}

static ClientSim *s_photoClient = nullptr;

extern "C" bool sdl3ImguiPhotoModeOn(void) {
    return s_photo.on;
}

/* Not while the 3D view is kept to the classic view's squares, where its
   camera is the window's and is not flown or turned. */
extern "C" bool sdl3ImguiPhotoModeOffered(void) {
    return !s_photo.on && !view3dKeptToWindow() &&
           photoKindNow(s_photoClient, nullptr) != SCENE3D_PHOTO_NONE;
}

extern "C" void sdl3ImguiPhotoModeEnter(void) {
    s_photo.enterAsked = true;
}

/* The controller's buttons photo mode uses, as they are now. */
static void photoPadButtons(const GamepadPhoto *pad, bool now[PHOTO_PAD_BUTTONS]) {
    now[PHOTO_PAD_SAVE]  = pad->save;
    now[PHOTO_PAD_HOME]  = pad->home;
    now[PHOTO_PAD_LEAVE] = pad->leave;
    now[PHOTO_PAD_HELP]  = pad->help;
}

/* The edges of the controller's own actions are the game's, and none of
   them is wanted while photo mode has the controller, nor the press that
   left it: each is read here and dropped. */
static void photoDrainPad(void) {
    (void)inputGamepadGetBuildSelectChange();
    (void)inputGamepadIsViewToggleEdge();
    (void)inputGamepadIsBuilderConfirmEdge();
    (void)inputGamepadIsPauseEdge();
    (void)inputGamepadIsQuickChatEdge();
    (void)inputGamepadIsBuildCursorToggleEdge();
    (void)inputGamepadIsBuildCancelEdge();
    (void)inputGamepadIsTankViewEdge();
    (void)inputGamepadIsViewPlayersEdge();
    (void)inputGamepadIsView3dToggleEdge();
    int kind = 0;
    while (inputGamepadConsumePingDirect(&kind)) {
    }
}

/* Every key and button as it stands now counts as already down, so the press
   that brought photo mode up or took it down is not read again as anything
   else. */
static void photoKeysAsTheyAre(void) {
    keyItems keys;
    windowGetKeys(&keys);
    s_photo.photoKeyWas = view3dKeyDown(keys.kiPhotoMode);
    s_photo.escWas      = view3dKeyDown(SDL_SCANCODE_ESCAPE);
    s_photo.saveWas     = view3dKeyDown(SDL_SCANCODE_F9);
    s_photo.homeWas     = view3dKeyDown(SDL_SCANCODE_HOME);
    s_photo.markersWas  = view3dKeyDown(SDL_SCANCODE_M);
    s_photo.helpWas     = view3dKeyDown(SDL_SCANCODE_H);
    GamepadPhoto pad;
    inputGamepadReadPhoto(&pad);
    photoPadButtons(&pad, s_photo.padWas);
}

static void photoPointerForget(void) {
    s_photo.leftDown = s_photo.rightDown = false;
    s_photo.havePointer = false;
    s_photo.panX = s_photo.panY = 0.0f;
    s_photo.dragX = s_photo.dragY = 0.0f;
    s_photo.wheel = 0.0f;
}

/* The window's event, which photo mode has kept from ImGui and the game
   (scene3dPhotoEventRoute). */
static void photoTakeEvent(const SDL_Event *ev) {
    switch (ev->type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            bool down = ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            if (ev->button.button == SDL_BUTTON_LEFT)  s_photo.leftDown = down;
            if (ev->button.button == SDL_BUTTON_RIGHT) s_photo.rightDown = down;
            s_photo.pointerX = ev->button.x;
            s_photo.pointerY = ev->button.y;
            s_photo.havePointer = true;
            break;
        }
        case SDL_EVENT_MOUSE_MOTION: {
            /* From where the pointer was, which an event pushed by a script
               with no movement of its own counts too. */
            float dx = s_photo.havePointer ? ev->motion.x - s_photo.pointerX
                                           : 0.0f;
            float dy = s_photo.havePointer ? ev->motion.y - s_photo.pointerY
                                           : 0.0f;
            s_photo.pointerX = ev->motion.x;
            s_photo.pointerY = ev->motion.y;
            s_photo.havePointer = true;
            if (s_photo.rightDown) {
                s_photo.dragX += dx;
                s_photo.dragY += dy;
            } else if (s_photo.leftDown) {
                s_photo.panX += dx;
                s_photo.panY += dy;
            }
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            s_photo.wheel += ev->wheel.y;
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            /* The controller's module keeps its own record of what is held;
               the edges it makes from these are dropped (photoDrainPad). */
            inputGamepadProcessEvent(ev);
            break;
        default:
            break;
    }
}

/* Photo mode comes up, where the game allows it now, or says why not. */
static void photoEnter(ClientSim *cs) {
    Scene3dPhotoWhy why = SCENE3D_PHOTO_WHY_NONE;
    Scene3dPhotoKind kind = photoKindNow(cs, &why);
    Scene3dView *view = sdl3DrawScene3dView();
    if (kind == SCENE3D_PHOTO_NONE || view == nullptr) {
        langid id = STR_PHOTO_WHY_NO_GAME;
        if (why == SCENE3D_PHOTO_WHY_NO_3D)   id = STR_PHOTO_WHY_NO_3D;
        if (why == SCENE3D_PHOTO_WHY_NO_TANK) id = STR_PHOTO_WHY_NO_TANK;
        if (why == SCENE3D_PHOTO_WHY_NETWORK) id = STR_PHOTO_WHY_NETWORK;
        photoNote(langGetText(id));
        return;
    }
    s_photo.on = true;
    s_photo.kind = kind;
    s_photo.pausedIt = false;
    s_photo.helpHidden = false;
    s_photo.markersHidden = false;
    s_photo.noteUntil = 0;
    photoPointerForget();
    photoKeysAsTheyAre();
    s_photo.camera = *scene3dViewCamera(view);
    s_photo.haveCamera = true;

    if (kind == SCENE3D_PHOTO_FULL) {
        /* The pause key's own pause, left as it is when it is on already. */
        if (scene3dPhotoPausesOnEnter(kind, userGamePaused())) {
            windowUserPause(cs, true);
            s_photo.pausedIt = true;
        }
        /* The flown camera starts where the camera is: looking at the same
           point, the same way, at the same slide and distance. */
        const Scene3dCamera *was = &s_photo.camera;
        float at[3];
        scene3dCameraLookedAt(was, at);
        Scene3dPhotoCam start = {};
        start.x = at[0];
        start.y = at[2];
        start.heading = was->yaw;
        start.tilt = was->slide;
        start.zoom = scene3dCameraZoomAllowed(gameFrontView3dZoom,
                                              gameFrontView3dSlide);
        start.lens = 1.0f;
        scene3dPhotoBegin(&s_photo.cam, &start);
        Scene3dPhotoLimits *lim = &s_photo.limits;
        SDL_zerop(lim);
        lim->homeX = start.x;
        lim->homeY = start.y;
        lim->travel = SCENE3D_PHOTO_TRAVEL;
        lim->mapSize = (float)MAP_ARRAY_SIZE;
        float tankX = start.x, tankY = start.y;
        clientMutexWaitFor();
        bool follows = clientSimOverviewWindowFollowsView(cs);
        if (!clientSimGetMyTankMapPosF(cs, &tankX, &tankY)) {
            tankX = start.x;
            tankY = start.y;
        }
        clientMutexRelease();
        if (follows) {
            lim->windowSquares = (float)MAIN_SCREEN_SIZE_X;
            lim->tankX = tankX;
            lim->tankY = tankY;
        }
    }
    /* Nothing the player was holding goes on being held by the tank. */
    inputResetHeldKeys();
    photoDrainPad();
    view3dLatchForget();
    sdl3DrawSetScene3dHoverSquare(-1, -1);
    s_closeMenuPopups = true;
    Sdl3DrawScene3dPhoto on = {};
    on.on = true;
    on.camera = false;
    on.zoom = 1.0f;
    on.markers = true;
    sdl3DrawSetScene3dPhoto(&on);
    SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "photo mode: on (%s)",
                 kind == SCENE3D_PHOTO_FULL ? "paused, free camera"
                                            : "camera unchanged");
}

/* Photo mode goes, and the camera, the interface and the pause are as they
   were when it came up. */
static void photoLeave(ClientSim *cs) {
    if (!s_photo.on) return;
    Scene3dView *view = sdl3DrawScene3dView();
    if (s_photo.kind == SCENE3D_PHOTO_FULL && s_photo.haveCamera &&
        view != nullptr) {
        scene3dViewCameraPutBack(view, &s_photo.camera);
    }
    sdl3DrawSetScene3dPhoto(nullptr);
    if (cs != nullptr &&
        scene3dPhotoUnpausesOnLeave(s_photo.pausedIt, userGamePaused())) {
        windowUserPause(cs, false);
    }
    s_photo.on = false;
    s_photo.leftThisFrame = true;
    s_photo.pausedIt = false;
    s_photo.haveCamera = false;
    photoPointerForget();
    inputResetHeldKeys();
    photoDrainPad();
    photoKeysAsTheyAre();
    SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "photo mode: off");
}

/* The end of a game: photo mode goes with it. The player's pause it turned
   on goes as pauses do once the game no longer allows them. */
static void photoForget(void) {
    if (s_photo.on) {
        Scene3dView *view = sdl3DrawScene3dView();
        if (s_photo.kind == SCENE3D_PHOTO_FULL && s_photo.haveCamera &&
            view != nullptr) {
            scene3dViewCameraPutBack(view, &s_photo.camera);
        }
        sdl3DrawSetScene3dPhoto(nullptr);
    }
    s_photo.on = false;
    s_photo.pausedIt = false;
    s_photo.haveCamera = false;
    s_photo.enterAsked = false;
    photoPointerForget();
}

/* F9 or the controller's A: the picture as the next frame draws it. */
static void photoShoot(void) {
    if (s_photo.shotOnItsWay) {
        photoNote(langGetText(STR_PHOTO_SAVE_BUSY));
        return;
    }
    size_t nameAt = 0;
    if (!view3dPicturePath(s_photo.shotPath, sizeof(s_photo.shotPath),
                           &nameAt)) {
        MessageArgs args = {};
        SDL_strlcpy(args.string1, "clips", sizeof(args.string1));
        photoNote(langGetTextFmt(STR_PHOTO_SAVE_FAILED, &args));
        return;
    }
    if (!sdl3DrawScene3dPhotoShot(s_photo.shotPath)) {
        photoNote(langGetText(STR_PHOTO_SAVE_BUSY));
        return;
    }
    s_photo.shotNameAt = nameAt;
    s_photo.shotOnItsWay = true;
}

/* Once a frame in a game, after the 3D view has been brought in line with
   its setting: the photo key, the menus' asking, whether photo mode can
   stay up, the picture's answer, and the help line and notes. */
static void photoFrame(ClientSim *cs) {
    s_photoClient = cs;
    ImGuiIO &io = ImGui::GetIO();
    ImGuiContext *g = ImGui::GetCurrentContext();
    keyItems keys;
    windowGetKeys(&keys);

    bool photoKey = view3dKeyDown(keys.kiPhotoMode);
    bool photoPress = photoKey && !s_photo.photoKeyWas;
    s_photo.photoKeyWas = photoKey;

    if (!s_photo.on) {
        /* The key, where nothing else has the keyboard. */
        bool keysFree = !io.WantTextInput &&
                        !imguiKeySetupIsCapturingInGameKey() &&
                        !(g != nullptr && g->OpenPopupStack.Size > 0) &&
                        !s_showSettings;
        bool ask = s_photo.enterAsked || (photoPress && keysFree);
        s_photo.enterAsked = false;
        /* Kept to the classic view's squares the key does nothing: the
           camera is the window's. */
        if (ask && cs != nullptr && !view3dKeptToWindow()) photoEnter(cs);
    } else {
        /* It goes when the game no longer has it to give, or when something
           comes up that wants the player: a dialog, a menu, an alliance
           request. */
        bool interrupted = (g != nullptr && g->OpenPopupStack.Size > 0) ||
                           s_allianceVisible || s_showSettings ||
                           io.WantTextInput;
        Scene3dPhotoKind kind = photoKindNow(cs, nullptr);
        bool escKey = view3dKeyDown(SDL_SCANCODE_ESCAPE);
        bool escPress = escKey && !s_photo.escWas;
        s_photo.escWas = escKey;
        GamepadPhoto pad;
        inputGamepadReadPhoto(&pad);
        bool padNow[PHOTO_PAD_BUTTONS];
        photoPadButtons(&pad, padNow);
        bool padLeave = padNow[PHOTO_PAD_LEAVE] && !s_photo.padWas[PHOTO_PAD_LEAVE];
        if (kind == SCENE3D_PHOTO_NONE || interrupted || photoPress ||
            escPress || padLeave || view3dKeptToWindow()) {
            photoLeave(cs);
        }
        s_photo.enterAsked = false;
    }

    /* The picture's answer, once the thread writing it has one. */
    int saved = sdl3DrawScene3dTakePhotoShotResult();
    if (saved != 0 && s_photo.shotOnItsWay) {
        s_photo.shotOnItsWay = false;
        MessageArgs args = {};
        size_t at = s_photo.shotNameAt < SDL_strlen(s_photo.shotPath)
                        ? s_photo.shotNameAt : 0;
        SDL_strlcpy(args.string1, s_photo.shotPath + at, sizeof(args.string1));
        photoNote(langGetTextFmt(saved > 0 ? STR_PHOTO_SAVED
                                           : STR_PHOTO_SAVE_FAILED, &args));
        /* The whole path in the log, for a machine with nobody at it. */
        SDL_Log("photo mode: %s %s", saved > 0 ? "saved" : "could not save",
                s_photo.shotPath);
    }

    if (!s_photo.on) {
        /* Why photo mode could not be had, over the game. */
        if (SDL_GetTicks() < s_photo.noteUntil) {
            ImDrawList *dl   = ImGui::GetForegroundDrawList();
            ImVec2      size = ImGui::CalcTextSize(s_photo.note);
            ImVec2      pos((io.DisplaySize.x - size.x) * 0.5f,
                            (float)MENU_BAR_HEIGHT + 12.0f);
            dl->AddRectFilled(ImVec2(pos.x - 8.0f, pos.y - 5.0f),
                              ImVec2(pos.x + size.x + 8.0f, pos.y + size.y + 5.0f),
                              ImGui::GetColorU32(ImGuiCol_PopupBg, 0.85f), 4.0f);
            dl->AddText(pos, ImGui::GetColorU32(ImGuiCol_Text), s_photo.note);
        }
        return;
    }

    /* The pointer goes while the picture is up. */
    ImGui::SetMouseCursor(ImGuiMouseCursor_None);

    /* The help line and the notes: the only things drawn over the picture,
       in a window of their own that the frame keeps when it leaves the rest
       out (photoKeepOwnDrawing). */
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoBackground |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoBringToFrontOnFocus |
                             ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("###photomode", nullptr, flags)) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float pad = ImGui::GetFontSize() * 0.5f;
        const float wrap = io.DisplaySize.x - pad * 6.0f;
        float bottom = io.DisplaySize.y - pad * 2.0f;
        if (!s_photo.helpHidden) {
            /* For the controller where one is in use. */
            bool usePad = inputGamepadIsConnected() &&
                          inputGamepadGetActiveHandle() != nullptr;
            const char *text;
            MessageArgs args = {};
            const char *leaveKey = photoKeyName();
            if (s_photo.kind == SCENE3D_PHOTO_FULL) {
                if (usePad) {
                    text = langGetText(STR_PHOTO_HELP_PAD);
                } else {
                    const char *up = keys.kiView3dSlideUp > 0
                        ? SDL_GetScancodeName((SDL_Scancode)keys.kiView3dSlideUp) : "";
                    const char *down = keys.kiView3dSlideDown > 0
                        ? SDL_GetScancodeName((SDL_Scancode)keys.kiView3dSlideDown) : "";
                    SDL_strlcpy(args.string1, up, sizeof(args.string1));
                    SDL_strlcpy(args.string2, down, sizeof(args.string2));
                    SDL_strlcpy(args.string3, leaveKey ? leaveKey : "",
                                sizeof(args.string3));
                    text = langGetTextFmt(STR_PHOTO_HELP_KEYS, &args);
                }
            } else if (usePad) {
                text = langGetText(STR_PHOTO_HELP_STILL_PAD);
            } else {
                SDL_strlcpy(args.string1, leaveKey ? leaveKey : "",
                            sizeof(args.string1));
                text = langGetTextFmt(STR_PHOTO_HELP_STILL, &args);
            }
            ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, wrap);
            ImVec2 pos(SDL_floorf((io.DisplaySize.x - size.x) * 0.5f),
                       SDL_floorf(bottom - size.y));
            dl->AddRectFilled(ImVec2(pos.x - pad, pos.y - pad * 0.6f),
                              ImVec2(pos.x + size.x + pad, pos.y + size.y + pad * 0.6f),
                              ImGui::GetColorU32(ImGuiCol_PopupBg, 0.75f), 4.0f);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), pos,
                        ImGui::GetColorU32(ImGuiCol_Text), text, nullptr, wrap);
            bottom = pos.y - pad * 2.0f;
        }
        if (SDL_GetTicks() < s_photo.noteUntil) {
            ImVec2 size = ImGui::CalcTextSize(s_photo.note, nullptr, false, wrap);
            ImVec2 pos(SDL_floorf((io.DisplaySize.x - size.x) * 0.5f),
                       SDL_floorf(bottom - size.y));
            dl->AddRectFilled(ImVec2(pos.x - pad, pos.y - pad * 0.6f),
                              ImVec2(pos.x + size.x + pad, pos.y + size.y + pad * 0.6f),
                              ImGui::GetColorU32(ImGuiCol_PopupBg, 0.85f), 4.0f);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), pos,
                        ImGui::GetColorU32(ImGuiCol_Text), s_photo.note,
                        nullptr, wrap);
        }
    }
    ImGui::End();
}

/* The frame's drawing is photo mode's own window alone while it is up, and
   in the frame it goes in, whose scene was drawn with its camera: the
   menu bar, the panels, the overlays and every note of the game's are left
   out, and only the help line and photo mode's notes go over the picture.
   The textures ImGui asked for this frame are kept, so its font and images
   stay as the renderer has them. */
static void photoKeepOwnDrawing(ImDrawData *data) {
    bool leaving = s_photo.leftThisFrame;
    s_photo.leftThisFrame = false;
    if ((!s_photo.on && !leaving) || data == nullptr) return;
    ImGuiWindow *own = ImGui::FindWindowByName("###photomode");
    ImDrawList *keep = (own != nullptr && own->WasActive) ? own->DrawList
                                                          : nullptr;
    bool found = false;
    for (int i = 0; keep != nullptr && i < data->CmdLists.Size; i++) {
        if (data->CmdLists[i] == keep) found = true;
    }
    data->CmdLists.resize(0);
    data->TotalVtxCount = 0;
    data->TotalIdxCount = 0;
    data->CmdListsCount = 0;
    if (found) {
        data->CmdLists.push_back(keep);
        data->CmdListsCount = 1;
        data->TotalVtxCount = keep->VtxBuffer.Size;
        data->TotalIdxCount = keep->IdxBuffer.Size;
    }
}

/* The camera's hands this frame, from the keys, the pointer and the
   controller, and what the scene is told. True while photo mode is up,
   for the view to leave the rest of its input and drawing alone. */
static bool photoSceneInput(ClientSim *cs, Scene3dView *view, float rx,
                            float ry, float rw, float rh) {
    (void)rx; (void)ry; (void)rw;
    if (!s_photo.on) return false;
    if (view == nullptr) return true;
    ImGuiIO &io = ImGui::GetIO();
    keyItems keys;
    windowGetKeys(&keys);

    /* The edges first, read every frame. */
    bool saveKey    = view3dKeyDown(SDL_SCANCODE_F9);
    bool homeKey    = view3dKeyDown(SDL_SCANCODE_HOME);
    bool markersKey = view3dKeyDown(SDL_SCANCODE_M);
    bool helpKey    = view3dKeyDown(SDL_SCANCODE_H);
    GamepadPhoto pad;
    bool havePad = inputGamepadReadPhoto(&pad);
    bool padNow[PHOTO_PAD_BUTTONS];
    photoPadButtons(&pad, padNow);
    bool padEdge[PHOTO_PAD_BUTTONS];
    for (int i = 0; i < PHOTO_PAD_BUTTONS; i++) {
        padEdge[i] = padNow[i] && !s_photo.padWas[i];
        s_photo.padWas[i] = padNow[i];
    }
    bool save    = (saveKey && !s_photo.saveWas) || padEdge[PHOTO_PAD_SAVE];
    bool home    = (homeKey && !s_photo.homeWas) || padEdge[PHOTO_PAD_HOME];
    bool markers = markersKey && !s_photo.markersWas;
    bool help    = (helpKey && !s_photo.helpWas) || padEdge[PHOTO_PAD_HELP];
    s_photo.saveWas = saveKey;
    s_photo.homeWas = homeKey;
    s_photo.markersWas = markersKey;
    s_photo.helpWas = helpKey;
    photoDrainPad();

    if (markers) s_photo.markersHidden = !s_photo.markersHidden;
    if (help) s_photo.helpHidden = !s_photo.helpHidden;
    if (save) photoShoot();

    Sdl3DrawScene3dPhoto say = {};
    say.on = true;
    say.markers = !s_photo.markersHidden;
    say.zoom = 1.0f;

    if (s_photo.kind != SCENE3D_PHOTO_FULL) {
        /* The camera stays the game's, following the tank with no key of
           the player's moving it. */
        view3dMoveCamera(cs, view, &keys, false);
        photoPointerForget();
        sdl3DrawSetScene3dPhoto(&say);
        return true;
    }

    Scene3dPhotoInput in = {};
    in.dt = io.DeltaTime;
    auto held = [](int sc) { return sc > 0 && view3dKeyDown(sc); };
    if (held(SDL_SCANCODE_A) || held(SDL_SCANCODE_LEFT)  || held(keys.kiScrollLeft))  in.across -= 1.0f;
    if (held(SDL_SCANCODE_D) || held(SDL_SCANCODE_RIGHT) || held(keys.kiScrollRight)) in.across += 1.0f;
    if (held(SDL_SCANCODE_W) || held(SDL_SCANCODE_UP)    || held(keys.kiScrollUp))    in.ahead  += 1.0f;
    if (held(SDL_SCANCODE_S) || held(SDL_SCANCODE_DOWN)  || held(keys.kiScrollDown))  in.ahead  -= 1.0f;
    if (held(SDL_SCANCODE_Q)) in.turn -= 1.0f;
    if (held(SDL_SCANCODE_E)) in.turn += 1.0f;
    if (held(SDL_SCANCODE_R) || held(keys.kiOverviewZoomOut)) in.zoom += 1.0f;
    if (held(SDL_SCANCODE_F) || held(keys.kiOverviewZoomIn))  in.zoom -= 1.0f;
    if (held(keys.kiView3dSlideUp))   in.tilt += 1.0f;
    if (held(keys.kiView3dSlideDown)) in.tilt -= 1.0f;
    if (held(SDL_SCANCODE_Z)) in.lens -= 1.0f;
    if (held(SDL_SCANCODE_X)) in.lens += 1.0f;
    in.fast = held(SDL_SCANCODE_LSHIFT) || held(SDL_SCANCODE_RSHIFT);
    in.home = home;
    if (havePad) {
        in.across += pad.lx;
        in.ahead  -= pad.ly;
        in.turn   += pad.rx;
        in.tilt   += pad.ry;
        if (pad.raise) in.zoom += 1.0f;
        if (pad.lower) in.zoom -= 1.0f;
        in.lens += pad.rt - pad.lt;
        in.fast = in.fast || pad.fast;
    }
    in.dragX = s_photo.dragX;
    in.dragY = s_photo.dragY;
    in.panX = s_photo.panX;
    in.panY = s_photo.panY;
    {
        /* A drag moves the ground under the pointer: the squares the
           picture's height spans at the point looked at. */
        float span = scene3dCameraGroundSpan(scene3dViewCamera(view));
        in.pxPerSquare = span > 0.0f ? rh / span : 0.0f;
    }
    in.wheel = (int)SDL_roundf(s_photo.wheel);
    s_photo.wheel -= (float)in.wheel;
    s_photo.dragX = s_photo.dragY = 0.0f;
    s_photo.panX = s_photo.panY = 0.0f;
    scene3dPhotoStep(&s_photo.cam, &s_photo.limits, &in);

    const Scene3dPhotoCam *shown = &s_photo.cam.shown;
    float slide = 0.0f, lookPitch = 0.0f;
    scene3dPhotoTiltPose(shown->tilt, &slide, &lookPitch);
    say.camera = true;
    say.slide = slide;
    say.zoom = shown->zoom;
    sdl3DrawSetScene3dPhoto(&say);
    scene3dViewSetOffTank(view, true);
    scene3dViewSetFocus(view, shown->x, shown->y, shown->heading);
    scene3dViewSetFocusFirst(view, true);
    scene3dViewLookKeep(view, true);
    scene3dViewSetLookAngles(view, 0.0f, lookPitch);
    scene3dViewSetLens(view, shown->lens);
    return true;
}
#else
/* No 3D view in this build, so nothing to switch (view3d_switch.h). */
extern "C" void sdl3ImguiView3dSwitch(void) {}
/* Nor any photo mode. */
extern "C" bool sdl3ImguiPhotoModeOn(void) { return false; }
extern "C" bool sdl3ImguiPhotoModeOffered(void) { return false; }
extern "C" void sdl3ImguiPhotoModeEnter(void) {}
extern "C" bool sdl3ImguiView3dSwitchEvent(const SDL_Event *ev) {
    (void)ev;
    return false;
}
extern "C" void sdl3ImguiView3dSwitchNotice(void) {}
/* Nor a Log Viewer or map editor view to open it in (view3d_setting.h). */
extern "C" bool view3dSettingOn(void) { return false; }
extern "C" void view3dSettingSet(bool on) { (void)on; }
extern "C" bool view3dSettingIsSwitchPress(const SDL_Event *ev) {
    (void)ev;
    return false;
}
extern "C" const char *view3dSettingKeyName(void) { return nullptr; }
#endif /* WINBOLO_SCENE3D */

/* -------------------------------------------------------
 * System Info panel
 * ------------------------------------------------------- */

/* Tick / brain timing graph state and the server telemetry text — only
 * populated while the System Info dialog is open. Sampled once per second
 * to match the ping graph's cadence: the figures change every tick, too fast
 * to read if they are redrawn as they change. */
#define SYS_GRAPH_SIZE 120   /* ~2 minutes at 1 sample/sec */
#define SYS_SAMPLE_PERIOD_MS 1000
static float    s_tickHistory[SYS_GRAPH_SIZE];
static float    s_brainHistory[SYS_GRAPH_SIZE];
static int      s_sysHistoryOffset = 0;
static int      s_sysHistoryCount  = 0;
static uint32_t s_sysLastSampleTick = 0;

/* What the panel shows of the local server sim, as of the last sample. */
typedef struct {
    bool         valid;          /* holds a read of the current sim */
    bool         hasBots;
    BotPoolStats pool;
    BotInfo      bots[MAX_TANKS];
    bool         botValid[MAX_TANKS];
    double       simLast;
    double       simEwma;
} SysServerStats;
static SysServerStats s_sysServer;

/* The Memory block's figures. Read every SYS_MEM_PERIOD_MS while the panel
 * is open and drawn from this cache between reads. The desktop and iOS show
 * it; the web and Android builds leave the block out. */
#define SYS_MEM_PERIOD_MS 2000
static ServerSimMemoryInfo s_sysMem;
static bool     s_sysMemValid    = false;  /* s_sysMem holds a read */
static bool     s_sysMemHosting  = false;  /* the read came from a hosted sim */
static uint32_t s_sysMemLastTick = 0;

static void sysInfoGraphReset(void) {
    memset(s_tickHistory, 0, sizeof(s_tickHistory));
    memset(s_brainHistory, 0, sizeof(s_brainHistory));
    s_sysHistoryOffset = 0;
    s_sysHistoryCount  = 0;
    s_sysLastSampleTick = 0;
    s_sysServer.valid = false;
    memset(&s_sysMem, 0, sizeof(s_sysMem));
    s_sysMemValid    = false;
    s_sysMemHosting  = false;
    s_sysMemLastTick = 0;
}

/* One memory figure in the largest unit that keeps it at 1 or more, to
 * three significant figures: "812 KB", "12.3 MB", "3.18 TB". Virtual sizes
 * run to millions of MB, which are hard to read as one long number. The
 * n/a text when it could not be read: a 0 there would read as a real
 * figure. */
static const char *sysInfoMemSize(char *buf, size_t bufSize, bool have,
                                  uint64_t bytes) {
    static const char *const units[] = { "B", "KB", "MB", "GB", "TB" };
    if (!have) return langGetText(STR_DLGSKIN_NA);
    double v = (double)bytes;
    int u = 0;
    while (v >= 1024.0 && u < (int)(sizeof(units) / sizeof(units[0])) - 1) {
        v /= 1024.0;
        u++;
    }
    if (u == 0 || v >= 100.0) snprintf(buf, bufSize, "%.0f %s", v, units[u]);
    else if (v >= 10.0)       snprintf(buf, bufSize, "%.1f %s", v, units[u]);
    else                      snprintf(buf, bufSize, "%.2f %s", v, units[u]);
    return buf;
}

#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
/* Re-read the figures when the last read is older than the period, or when
 * the game changed between hosted and joined since it. The accessor takes
 * the server mutex itself, so the hosted server's tick on the timer thread
 * is not running while it reads. */
static void sysInfoMemorySample(ServerSim *spSim) {
    uint32_t now = (uint32_t)SDL_GetTicks();
    bool hosting = (spSim != NULL);
    if (s_sysMemValid && hosting == s_sysMemHosting &&
        now - s_sysMemLastTick < SYS_MEM_PERIOD_MS) return;
    s_sysMemLastTick = now;
    s_sysMemHosting  = hosting;
    if (hosting) {
        serverSimGetMemoryInfo(spSim, &s_sysMem);
    } else {
        memset(&s_sysMem, 0, sizeof(s_sysMem));
        (void)serverSimReadProcessMemory(&s_sysMem.process);
    }
    s_sysMemValid = true;
}

static void sysInfoMemLists(const ServerSimListCounts *c) {
    ImGui::Text("    %s %u, %s %u, %s %u",
                langGetText(STR_DLGSYSINFO_MEM_EXPLOSIONS), c->explosions,
                langGetText(STR_DLGSYSINFO_MEM_TANK_EXPLOSIONS), c->tankExplosions,
                langGetText(STR_DLGSYSINFO_MEM_SHELLS), c->shells);
    ImGui::Text("    %s %u, %s %u, %s %u, %s %u, %s %u, %s %u",
                langGetText(STR_DLGSYSINFO_MEM_MINE_EXPLOSIONS), c->minesExplosions,
                langGetText(STR_DLGSYSINFO_MEM_FLOOD_FILL), c->floodFill,
                langGetText(STR_DLGSYSINFO_MEM_BUILDING), c->building,
                langGetText(STR_DLGSYSINFO_MEM_RUBBLE), c->rubble,
                langGetText(STR_DLGSYSINFO_MEM_SWAMP), c->swamp,
                langGetText(STR_DLGSYSINFO_MEM_GRASS), c->grass);
}

/* The Memory block. Process figures always; the Lua heaps and the list
 * counts only when this process hosts the server. */
static void renderSysInfoMemory(ServerSim *spSim) {
    char a[32], b[32];
    const ServerSimProcessMemory *pm = &s_sysMem.process;

    sysInfoMemorySample(spSim);

    ImGui::Separator();
    ImGui::TextUnformatted(langGetText(STR_DLGSYSINFO_MEMORY));
    ImGui::Text("  %s: %s (%s: %s)",
                langGetText(STR_DLGSYSINFO_MEM_RESIDENT),
                sysInfoMemSize(a, sizeof(a), pm->haveRss, pm->rss),
                langGetText(STR_DLGSYSINFO_MEM_PEAK),
                sysInfoMemSize(b, sizeof(b), pm->havePeakRss, pm->peakRss));
    ImGui::Text("  %s: %s", langGetText(STR_DLGSYSINFO_MEM_PRIVATE),
                sysInfoMemSize(a, sizeof(a), pm->havePriv, pm->priv));
    ImGui::Text("  %s: %s", langGetText(STR_DLGSYSINFO_MEM_VIRTUAL),
                sysInfoMemSize(a, sizeof(a), pm->haveVirt, pm->virt));
    if (!s_sysMemHosting) return;

    ImGui::Text("  %s: %s (%s: %d)", langGetText(STR_DLGSYSINFO_MEM_LUA),
                sysInfoMemSize(a, sizeof(a), true, s_sysMem.luaTotalBytes),
                langGetText(STR_DLGSYSINFO_MEM_BOTS), s_sysMem.botCount);
    for (int i = 0; i < MAX_TANKS; i++) {
        if (!s_sysMem.botLuaValid[i]) continue;
        ImGui::Text("    %s %d: %s", langGetText(STR_DLGSYSINFO_MEM_BOT), i,
                    sysInfoMemSize(a, sizeof(a), true, s_sysMem.botLuaBytes[i]));
    }
    ImGui::Text("  %s:", langGetText(STR_DLGSYSINFO_MEM_SERVER_LISTS));
    sysInfoMemLists(&s_sysMem.serverLists);
    ImGui::Text("  %s (%d):", langGetText(STR_DLGSYSINFO_MEM_BOT_LISTS),
                s_sysMem.botListCount);
    sysInfoMemLists(&s_sysMem.botLists);
}
#endif

/* A row's explanation, wrapped to a readable width, on hover or focus. */
static void sysInfoTip(int id) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    if (ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
        ImGui::TextUnformatted(langGetText(id));
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

#if defined(WINBOLO_SCENE3D)
/* The 3D view's own count of the video memory it asked for
 * (scene3d_vram.h), with the peak since it was last started again, and
 * opened, the kinds it is made of. The figures are kept as each resource is
 * made and released, so reading them costs a copy under a spin lock. */
static void sysInfoVram3d(const Scene3dVramFigures *f) {
    static const struct { Scene3dVramKind kind; int name; } kinds[] = {
        { SCENE3D_VRAM_GROUND,  STR_DLGSYSINFO_VRAM_GROUND },
        { SCENE3D_VRAM_MODELS,  STR_DLGSYSINFO_VRAM_MODELS },
        { SCENE3D_VRAM_SKIN,    STR_DLGSYSINFO_VRAM_SKIN },
        { SCENE3D_VRAM_SHADOW,  STR_DLGSYSINFO_VRAM_SHADOW },
        { SCENE3D_VRAM_TARGETS, STR_DLGSYSINFO_VRAM_TARGETS },
        { SCENE3D_VRAM_EFFECTS, STR_DLGSYSINFO_VRAM_EFFECTS },
        { SCENE3D_VRAM_UPLOADS, STR_DLGSYSINFO_VRAM_UPLOADS },
        { SCENE3D_VRAM_OTHER,   STR_DLGSYSINFO_VRAM_OTHER },
    };
    char a[32], b[32], label[192];
    snprintf(label, sizeof(label), "%s: %s (%s: %s)###sysVram3d",
             langGetText(STR_DLGSYSINFO_VRAM3D),
             sysInfoMemSize(a, sizeof(a), true, f->total),
             langGetText(STR_DLGSYSINFO_MEM_PEAK),
             sysInfoMemSize(b, sizeof(b), true, f->peak));
    bool open = ImGui::TreeNode(label);
    sysInfoTip(STR_DLGSYSINFO_VRAM3D_TIP);
    if (!open) return;
    for (const auto &k : kinds) {
        ImGui::Text("%s: %s (%u)", langGetText(k.name),
                    sysInfoMemSize(a, sizeof(a), true, f->bytes[k.kind]),
                    (unsigned)f->count[k.kind]);
    }
    ImGui::TreePop();
}
#endif

/* The Graphics card block: each row only where its figure can be had. The
 * wait is from the CPU rows' sample (client_frontend_cpu.h). */
static void renderSysInfoGraphics(const ClientFrontCpuFigures *cpu) {
    const bool haveWait = cpu->valid && cpu->haveWait;
    GpuUsageFigures sys;
    bool rows[GPU_USAGE_ROWS];
    {
        SDL_GPUDevice *device = sdl3DrawGetGpuDevice();
        const char *name = NULL;
        if (device != NULL) {
            name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device),
                                         SDL_PROP_GPU_DEVICE_NAME_STRING, NULL);
        }
        gpuUsageWanted(name);
    }
    gpuUsageGet(&sys);
    const int sysRows = gpuUsageRows(&sys, rows);
#if defined(WINBOLO_SCENE3D)
    Scene3dVramFigures vram;
    scene3dVramGet(&vram);
    const bool haveVram3d = scene3dVramShown(&vram);
#else
    const bool haveVram3d = false;
#endif
    if (!haveWait && !haveVram3d && sysRows == 0) return;
    ImGui::Separator();
    ImGui::TextUnformatted(langGetText(STR_DLGSYSINFO_GPU));
    if (sysRows > 0 && sys.card[0] != '\0') {
        ImGui::Text("  %s %s%s", langGetText(STR_DLGSYSINFO_GPU_CARD), sys.card,
                    sys.cardIsGames ? "" : langGetText(STR_DLGSYSINFO_GPU_CARD_GUESS));
        sysInfoTip(STR_DLGSYSINFO_GPU_CARD_TIP);
    }
    char a[32], b[32];
    if (rows[GPU_USAGE_ROW_USAGE]) {
        ImGui::Text("  %s %.1f %%", langGetText(STR_DLGSYSINFO_GPU_USE), sys.usagePct);
        sysInfoTip(STR_DLGSYSINFO_GPU_USE_TIP);
    }
    if (rows[GPU_USAGE_ROW_USAGE_CARD]) {
        ImGui::Text("  %s %.1f %%", langGetText(STR_DLGSYSINFO_GPU_BUSY), sys.usagePct);
        sysInfoTip(STR_DLGSYSINFO_GPU_BUSY_TIP);
    }
    if (haveWait) {
        ImGui::Text("  %s %.2f ms (%.1f %%)", langGetText(STR_DLGSYSINFO_GPU_WAIT),
                    cpu->waitMsPerFrame, cpu->waitPct);
        sysInfoTip(STR_DLGSYSINFO_GPU_WAIT_TIP);
    }
    if (rows[GPU_USAGE_ROW_LOCAL]) {
        if (sys.haveLocalBudget) {
            ImGui::Text("  %s %s (%s %s)", langGetText(STR_DLGSYSINFO_GPU_LOCAL),
                        sysInfoMemSize(a, sizeof(a), true, sys.localBytes),
                        langGetText(STR_DLGSYSINFO_GPU_BUDGET),
                        sysInfoMemSize(b, sizeof(b), true, sys.localBudget));
        } else {
            ImGui::Text("  %s %s", langGetText(STR_DLGSYSINFO_GPU_LOCAL),
                        sysInfoMemSize(a, sizeof(a), true, sys.localBytes));
        }
        sysInfoTip(STR_DLGSYSINFO_GPU_LOCAL_TIP);
    }
    if (rows[GPU_USAGE_ROW_SHARED]) {
        if (sys.haveSharedBudget) {
            ImGui::Text("  %s %s (%s %s)", langGetText(STR_DLGSYSINFO_GPU_SHARED),
                        sysInfoMemSize(a, sizeof(a), true, sys.sharedBytes),
                        langGetText(STR_DLGSYSINFO_GPU_BUDGET),
                        sysInfoMemSize(b, sizeof(b), true, sys.sharedBudget));
        } else {
            ImGui::Text("  %s %s", langGetText(STR_DLGSYSINFO_GPU_SHARED),
                        sysInfoMemSize(a, sizeof(a), true, sys.sharedBytes));
        }
        sysInfoTip(STR_DLGSYSINFO_GPU_SHARED_TIP);
    }
    if (rows[GPU_USAGE_ROW_CARD_MEM]) {
        ImGui::Text("  %s %s / %s", langGetText(STR_DLGSYSINFO_GPU_CARDMEM),
                    sysInfoMemSize(a, sizeof(a), true, sys.cardUsed),
                    sysInfoMemSize(b, sizeof(b), true, sys.cardTotal));
        sysInfoTip(STR_DLGSYSINFO_GPU_CARDMEM_TIP);
    }
#if defined(WINBOLO_SCENE3D)
    if (haveVram3d) sysInfoVram3d(&vram);
#endif
}

/* Sample once per second, for the graphs and the text together. The
 * figures are the values from server_lifecycle / bot_manager — already
 * updated each tick by the server timer thread. */
static void sysInfoServerSample(ServerSim *spSim) {
    uint32_t now = (uint32_t)SDL_GetTicks();
    if (s_sysServer.valid && now - s_sysLastSampleTick < SYS_SAMPLE_PERIOD_MS) return;
    s_sysLastSampleTick = now;

    double tickLast = 0.0, tickEwma = 0.0;

    /* The server timer thread writes these file-statics every
     * tick. Take the same mutex serverInstanceTick uses so the
     * snapshot is consistent. */
    threadsWaitForMutex();
    s_sysServer.hasBots = serverSimHasAnyBot(spSim);
    serverSimGetBotPoolStats(spSim, &s_sysServer.pool);
    for (int i = 0; i < MAX_TANKS; i++) {
        s_sysServer.botValid[i] = serverSimGetBotInfo(spSim, (BYTE)i, &s_sysServer.bots[i]);
    }
    serverLifecycleGetTickStats(&tickLast, &tickEwma);
    serverLifecycleGetSimStats(&s_sysServer.simLast, &s_sysServer.simEwma);
    threadsReleaseMutex();
    s_sysServer.valid = true;

    s_tickHistory[s_sysHistoryOffset]  = (float)tickLast;
    s_brainHistory[s_sysHistoryOffset] = (float)s_sysServer.pool.lastBrainPhaseMs;
    s_sysHistoryOffset = (s_sysHistoryOffset + 1) % SYS_GRAPH_SIZE;
    if (s_sysHistoryCount < SYS_GRAPH_SIZE) s_sysHistoryCount++;
}

static void renderSysInfoContent(void) {
    /* Each row is the share of the last second of real time spent on that
     * work (client_frontend_cpu.h). Total is the sum of the four rows above
     * it, all timed on the main thread. */
    ClientFrontCpuFigures cpu;
    clientFrontCpuGet(&cpu);

    /* The local server sim, when this process hosts one (single-player or
     * local listen-server); NULL for a game joined on a remote server. */
    ServerSim *spSim = gameFrontGetServerSim();

    ImGui::Text("%s %d fps", langGetText(STR_DLGSYSINFO_FRAMERATE), drawGetFrameRate());
    ImGui::Separator();
    ImGui::TextUnformatted(langGetText(STR_DLGSYSINFO_CPUUSAGE));
    ImGui::Text("  %s %.2f %%", langGetText(STR_DLGSYSINFO_DRAWING),
                cpu.pct[CLIENT_FRONT_CPU_GRAPHICS]);
    sysInfoTip(STR_DLGSYSINFO_DRAWING_TIP);
    ImGui::Text("  %s %.2f %%", langGetText(STR_DLGSYSINFO_SIMMODELING),
                cpu.pct[CLIENT_FRONT_CPU_SIM]);
    ImGui::Text("  %s %.2f %%", langGetText(STR_DLGSYSINFO_NETWORK),
                cpu.pct[CLIENT_FRONT_CPU_NET]);
    ImGui::Text("  %s %.2f %%", langGetText(STR_DLGSYSINFO_AITANKS),
                cpu.pct[CLIENT_FRONT_CPU_AI]);
    ImGui::Separator();
    ImGui::Text("  %s %.2f %%", langGetText(STR_DLGSYSINFO_TOTAL),
                cpu.mainThreadPct);
    /* The hosted server's tick, below the Total and not part of it: on the
     * desktop and Android it runs on a thread of its own. */
    if (spSim != NULL) {
        ImGui::Text("  %s %.2f %%", langGetText(STR_DLGSYSINFO_HOSTSERVER),
                    cpu.pct[CLIENT_FRONT_CPU_SERVER]);
        ImGui::SetItemTooltip("%s", langGetText(STR_DLGSYSINFO_HOSTSERVER_TIP));
    }
#if defined(WINBOLO_SCENE3D)
    /* What the automatic 3D quality check last came to on this machine. */
    {
        char last[256];
        if (!imguiAutoQualityLastText(last, sizeof(last))) {
            SDL_strlcpy(last, langGetText(STR_AUTOQ_SYSINFO_NONE), sizeof(last));
        }
        ImGui::Separator();
        ImGui::Text("%s: %s", langGetText(STR_AUTOQ_SYSINFO), last);
    }
#endif
#if defined(WINBOLO_FRAME_GRAPH)
    /* The frame-time graph over the game: its tick box is here with the
       other figures of how the game is running, and works in the classic
       view as in the 3D one. */
    {
        bool shown = frameGraphShown();
        if (ImGui::Checkbox(langGetText(STR_FRAMEGRAPH_SHOW), &shown)) {
            frameGraphSetShown(shown);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            keyItems keys;
            windowGetKeys(&keys);
            const char *name = keys.kiFrameGraph > 0
                ? SDL_GetScancodeName((SDL_Scancode)keys.kiFrameGraph) : "";
            MessageArgs args;
            SDL_zero(args);
            SDL_strlcpy(args.string1,
                        (name != nullptr && name[0] != '\0') ? name : "-",
                        sizeof(args.string1));
            ImGui::SetTooltip("%s", langGetTextFmt(STR_FRAMEGRAPH_SHOW_TIP, &args));
        }
    }
#endif

    renderSysInfoGraphics(&cpu);

#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
    /* Memory sits above the server telemetry because it is the smaller
     * block. */
    renderSysInfoMemory(spSim);
#endif

    /* Server-side bot/sim telemetry. Only present when a local
     * server sim is ticking (single-player or local listen-server). */
    if (spSim == NULL) {
        /* Hosting again starts from a fresh read, not the last game's. */
        s_sysServer.valid = false;
    } else {
        sysInfoServerSample(spSim);

        const BotPoolStats &ps = s_sysServer.pool;
        const BotInfo *botInfos = s_sysServer.bots;
        const bool *botInfoValid = s_sysServer.botValid;
        const double simLast = s_sysServer.simLast;
        const double simEwma = s_sysServer.simEwma;
        const bool hasBots = s_sysServer.hasBots;

        ImGui::Separator();
        ImGui::TextUnformatted(langGetText(STR_DLGSYSINFO_SERVER));

        if (hasBots) {
            if (ps.workerCount == 0) {
                ImGui::Text("%s: single-thread (%d active bots), target=%.1fms/bot",
                            langGetText(STR_DLGSYSINFO_BOTPOOL),
                            ps.activeBots, ps.currentTargetMs);
            } else {
                ImGui::Text("%s: %d workers (%d active bots), target=%.1fms/bot",
                            langGetText(STR_DLGSYSINFO_BOTPOOL),
                            ps.workerCount, ps.activeBots, ps.currentTargetMs);
            }
        }

        /* Tick wall-clock chart. Show min/avg/max over the
         * sample window above the plot, like the ping graph
         * does. Y-axis capped so the 20ms budget is visible
         * within frame even when ticks are well under it. */
        if (s_sysHistoryCount > 1) {
            float minTick = s_tickHistory[0];
            float maxTick = s_tickHistory[0];
            float sumTick = 0;
            for (int i = 0; i < s_sysHistoryCount; i++) {
                float v = s_tickHistory[i];
                if (v < minTick) minTick = v;
                if (v > maxTick) maxTick = v;
                sumTick += v;
            }
            float avgTick = sumTick / (float)s_sysHistoryCount;
            float plotMax = (maxTick > 25.0f) ? maxTick * 1.2f : 25.0f;
            ImGui::Text("%s: min=%.1fms avg=%.1fms max=%.1fms (budget=20ms)",
                        langGetText(STR_DLGSYSINFO_TICK),
                        minTick, avgTick, maxTick);
            ImGui::PlotLines("##tick", s_tickHistory, s_sysHistoryCount,
                             s_sysHistoryOffset, nullptr,
                             0.0f, plotMax,
                             ImVec2(ImGui::GetContentRegionAvail().x, 60));
        }

        /* Brain phase chart — only when there are bots. */
        if (hasBots && s_sysHistoryCount > 1) {
            float maxBrain = 0;
            for (int i = 0; i < s_sysHistoryCount; i++) {
                if (s_brainHistory[i] > maxBrain) maxBrain = s_brainHistory[i];
            }
            if (maxBrain < 1.0f) maxBrain = 1.0f;
            ImGui::Text("%s: EWMA=%.1fms",
                        langGetText(STR_DLGSYSINFO_BRAIN),
                        ps.ewmaBrainPhaseMs);
            ImGui::PlotLines("##brain", s_brainHistory, s_sysHistoryCount,
                             s_sysHistoryOffset, nullptr,
                             0.0f, maxBrain * 1.2f,
                             ImVec2(ImGui::GetContentRegionAvail().x, 40));
        }

        if (hasBots) {
            /* Overrun rate against thinks, computed as the dedicated
             * server's bot report does; 0 when nothing has thought yet. */
            double poolRate = ps.totalThinks > 0
                ? (double)ps.totalOverruns * 100.0 / (double)ps.totalThinks
                : 0.0;
            ImGui::Text("%s: %u (%.2f%%), peak think=%.2fms",
                        langGetText(STR_DLGSYSINFO_BRAIN_OVERRUNS),
                        ps.totalOverruns, poolRate, ps.maxThinkMs);
            /* One row per thinking bot: the last think's wall-clock, the
             * peak this game, and its overruns against its thinks. The
             * budget hook stops a think at the target, so a bot that
             * overruns every tick reads as "last" at the target rather
             * than above it. */
            for (int i = 0; i < MAX_TANKS; i++) {
                if (!botInfoValid[i] || !botInfos[i].hasBrain) continue;
                double rate = botInfos[i].thinkCount > 0
                    ? (double)botInfos[i].overrunCount * 100.0
                          / (double)botInfos[i].thinkCount
                    : 0.0;
                ImGui::Text("  bot[%d] %s: last=%.2fms peak=%.2fms, %u/%u (%.2f%%)",
                            i, botInfos[i].brainName,
                            botInfos[i].lastThinkMs, botInfos[i].maxThinkMs,
                            botInfos[i].overrunCount, botInfos[i].thinkCount,
                            rate);
            }
        }

        /* Text-only stats for the remaining metrics. simLast > 0
         * means at least one running-state tick has happened —
         * suppress the line otherwise. */
        if (simLast > 0.0) {
            ImGui::Text("%s: last=%.1fms EWMA=%.1fms",
                        langGetText(STR_DLGSYSINFO_SIMULATION),
                        simLast, simEwma);
        }
        if (hasBots) {
            ImGui::Text("%s: last=%.1fms EWMA=%.1fms",
                        langGetText(STR_DLGSYSINFO_BOTPREP),
                        ps.lastSerialMs, ps.ewmaSerialMs);
        }
    }
}

/* Size and place one of the in-window Session Info panels. On iOS the panel
 * opens centred and no bigger than nine tenths of the screen each way, so it
 * fits a phone held in landscape and scrolls inside; elsewhere it opens at
 * the given size on first use and is left where the player puts it. */
static void infoPanelSizeNext(float w, float h) {
#if BOLO_MOBILE
    if (uiModeIsTablet()) {
        ImGuiViewport *vp = ImGui::GetMainViewport();
        float maxW = vp->Size.x * 0.9f;
        float maxH = vp->Size.y * 0.9f;
        float minW = 280 * s_uiScale;
        float minH = 200 * s_uiScale;
        if (w > maxW) w = maxW;
        if (h > maxH) h = maxH;
        if (minW > maxW) minW = maxW;
        if (minH > maxH) minH = maxH;
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f,
                                       vp->Pos.y + vp->Size.y * 0.5f),
                                ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Appearing);
        ImGui::SetNextWindowSizeConstraints(ImVec2(minW, minH), ImVec2(maxW, maxH));
        return;
    }
#endif
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(280 * s_uiScale, 200 * s_uiScale),
                                        ImVec2(FLT_MAX, FLT_MAX));
}

static void renderSysInfoPanel(void) {
    if (!s_showSysInfo || s_popSysInfo.open) return;

    infoPanelSizeNext(440 * s_uiScale, 600 * s_uiScale);
    char title[128];
    snprintf(title, sizeof(title), "%s###sysinfo", langGetText(STR_DLGSYSINFO_TITLE));
    if (!ImGui::Begin(title, &s_showSysInfo)) {
        ImGui::End();
        return;
    }
    renderSysInfoContent();
    ImGui::End();
}

/* -------------------------------------------------------
 * Network Info panel
 * ------------------------------------------------------- */

/* Ping graph state — only populated while the dialog is open */
#define PING_GRAPH_SIZE 120  /* ~2 minutes at ~1 sample/sec */
static float s_pingHistory[PING_GRAPH_SIZE];
static int   s_pingHistoryOffset = 0;  /* Next write position (circular) */
static int   s_pingHistoryCount  = 0;  /* Total samples written */
static uint32_t s_pingLastSampleTick = 0;

/* KB/s graph state */
static float s_kbInHistory[PING_GRAPH_SIZE];
static float s_kbOutHistory[PING_GRAPH_SIZE];
static int   s_kbHistoryOffset = 0;
static int   s_kbHistoryCount  = 0;

static void pingGraphReset(void) {
    memset(s_pingHistory, 0, sizeof(s_pingHistory));
    s_pingHistoryOffset = 0;
    s_pingHistoryCount  = 0;
    s_pingLastSampleTick = 0;
    memset(s_kbInHistory, 0, sizeof(s_kbInHistory));
    memset(s_kbOutHistory, 0, sizeof(s_kbOutHistory));
    s_kbHistoryOffset = 0;
    s_kbHistoryCount  = 0;
}

static void pingGraphSample(int pingMs, int bpsIn, int bpsOut) {
    uint32_t now = SDL_GetTicks();
    /* Sample roughly once per second */
    if (now - s_pingLastSampleTick < 1000 && s_pingHistoryCount > 0) return;
    s_pingLastSampleTick = now;
    s_pingHistory[s_pingHistoryOffset] = (float)pingMs;
    s_pingHistoryOffset = (s_pingHistoryOffset + 1) % PING_GRAPH_SIZE;
    if (s_pingHistoryCount < PING_GRAPH_SIZE) s_pingHistoryCount++;

    s_kbInHistory[s_kbHistoryOffset] = (float)bpsIn / 1024.0f;
    s_kbOutHistory[s_kbHistoryOffset] = (float)bpsOut / 1024.0f;
    s_kbHistoryOffset = (s_kbHistoryOffset + 1) % PING_GRAPH_SIZE;
    if (s_kbHistoryCount < PING_GRAPH_SIZE) s_kbHistoryCount++;
}

static void renderNetInfoContent(ClientSim *cs) {
    char str[256];
    int  ping = 0, ppsec = 0, numErrors = 0;
    int  ppsIn = 0, ppsOut = 0;
    int  bpsIn = 0, bpsOut = 0;
    int  snapshotsRecv = 0, snapshotsLost = 0, snapshotsLostTotal = 0;

    /* Server address: show the real IP/host as a clickable join-link when in a
     * networked game (reverse-DNS resolved asynchronously, visual only). Falls
     * back to the legacy label ("Single Player Game") otherwise. */
    {
        char dispIp[BOLO_ADDR_STR_LEN];
        unsigned dispPort = 0;
        if (guiServerDisplayAddress(cs, dispIp, sizeof(dispIp), &dispPort)) {
            ImGui::TextUnformatted(langGetText(STR_DLGNETINFO_SERVER));
            ImGui::SameLine();
            guiServerAddressLink(cs, dispIp, dispPort);
        } else {
            netGetServerAddressStr(cs, str);
            ImGui::Text("%s %s", langGetText(STR_DLGNETINFO_SERVER), str);
        }
    }

    /* Client in a networked game: prepend player location to port */
    if (clientSimGetNetType(cs) != netSingle) {
        char addr[256];
        clientSimGetPlayerLocation(cs, clientSimGetMyPlayerNum(cs), addr,
                                   sizeof(addr));
        netGetOurAddressStr(cs, str);
        /* The ":port" suffix: after the ']' of a bracketed IPv6 address,
         * else from the only ':' of "host:port". A bare IPv6 address with
         * several ':' and no brackets has no port to take. */
        const char *portPart = NULL;
        if (str[0] == '[') {
            const char *closeBracket = strchr(str, ']');
            if (closeBracket && closeBracket[1] == ':') {
                portPart = closeBracket + 1;
            }
        } else {
            const char *colon = strchr(str, ':');
            if (colon && strchr(colon + 1, ':') == NULL) {
                portPart = colon;
            }
        }
        if (portPart) {
            size_t addrLen = strlen(addr);
            strncat(addr, portPart, sizeof(addr) - addrLen - 1);
        }
        ImGui::Text("%s %s", langGetText(STR_DLGNETINFO_THISGAME), addr);
    } else {
        netGetOurAddressStr(cs, str);
        ImGui::Text("%s %s", langGetText(STR_DLGNETINFO_THISGAME), str);
    }

    netGetStats(cs, str, &ping, &ppsec, &numErrors);
    /* Prefer stats from new UDP transport when active */
    if (clientSimHasTransport(cs)) {
        uint16_t udpPing = clientSimGetNetPing(cs);
        if (udpPing > 0) ping = (int)udpPing;
        int udpErrors = 0;
        clientSimGetUdpNetStats(cs, &ppsIn, &ppsOut, &bpsIn, &bpsOut, &udpErrors,
                                &snapshotsRecv, &snapshotsLost, &snapshotsLostTotal);
        numErrors = udpErrors;
    }
    ImGui::Separator();
    ImGui::Text("%s %s", langGetText(STR_DLGNETINFO_STATUS), str);
    {
        MessageArgs args = {};
        args.number = ping;
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGNETINFO_SERVERPING, &args));
    }
    {
        MessageArgs args = {};
        args.number = ppsIn;
        args.number2 = ppsOut;
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGNETINFO_PACKETS_RATE, &args));
    }
    {
        MessageArgs args = {};
        SDL_snprintf(args.string1, sizeof(args.string1), "%.1f", (float)bpsIn / 1024.0f);
        SDL_snprintf(args.string2, sizeof(args.string2), "%.1f", (float)bpsOut / 1024.0f);
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGNETINFO_KB_RATE, &args));
    }
    {
        MessageArgs args = {};
        args.number = numErrors;
        args.number2 = clientSimHasTransport(cs) ? clientSimGetMapResyncCount(cs) : 0;
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGNETINFO_ERRORS, &args));
    }
    /* Inbound snapshot loss.  Computed from serverTick gaps — counts
     * snapshots the wire dropped before reaching us, distinct from the
     * cumulative "errors" line above.  Shows current 1-second window
     * (percent + raw counts) plus a game-long lost count. */
    {
        int total = snapshotsRecv + snapshotsLost;
        MessageArgs args = {};
        if (total > 0) {
            args.number = (snapshotsLost * 100 + total / 2) / total;
        } else {
            args.number = 0;
        }
        args.number2 = snapshotsLost;
        args.number3 = total;
        args.number4 = snapshotsLostTotal;
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGNETINFO_LOSS, &args));
    }

    /* Client prediction reconciliations for the last 1-second window —
     * count plus average/peak position error. */
    if (clientSimHasTransport(cs)) {
        int count = 0;
        float avgErrPx = 0.0f, maxErrPx = 0.0f, renderOffsetPx = 0.0f;
        clientSimGetReconcileStats(cs, &count, &avgErrPx, &maxErrPx, &renderOffsetPx);
        MessageArgs args = {};
        args.number = count;
        SDL_snprintf(args.string1, sizeof(args.string1), "%.1f", avgErrPx);
        SDL_snprintf(args.string2, sizeof(args.string2), "%.1f", maxErrPx);
        SDL_snprintf(args.string3, sizeof(args.string3), "%.1f", renderOffsetPx);
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGNETINFO_RECONCILE, &args));
    }

    /* Measurement-only timing estimator (client_timing). Dev-internal
     * readout to validate the estimates on real / -netimpair links before
     * anything consumes them — plain literals, not localized. */
    if (clientSimHasTransport(cs)) {
        int clockOffsetTicks = 0, jitterMs = 0, timingRttMs = 0, depthTicks = 0;
        clientSimGetTimingStats(cs, &clockOffsetTicks, &jitterMs, &timingRttMs,
                                &depthTicks);
        ImGui::Text("Timing: rtt %dms  jitter %dms", timingRttMs, jitterMs);
        ImGui::Text("  clock off %dt  pipe depth %dt", clockOffsetTicks,
                    depthTicks);
    }

    /* Ping graph */
    pingGraphSample(ping, bpsIn, bpsOut);
    if (s_pingHistoryCount > 1) {
        float minPing = s_pingHistory[0], maxPing = s_pingHistory[0], sumPing = 0;
        for (int i = 0; i < s_pingHistoryCount; i++) {
            float v = s_pingHistory[i];
            if (v < minPing) minPing = v;
            if (v > maxPing) maxPing = v;
            sumPing += v;
        }
        float avgPing = sumPing / (float)s_pingHistoryCount;
        if (maxPing < 10) maxPing = 10;

        ImGui::Separator();
        {
            MessageArgs args = {};
            args.number = (int)minPing;
            args.number2 = (int)avgPing;
            args.number3 = (int)maxPing;
            ImGui::TextUnformatted(langGetTextFmt(STR_DLGNETINFO_PINGGRAPH, &args));
        }
        ImGui::PlotLines("##ping", s_pingHistory, s_pingHistoryCount,
                         s_pingHistoryOffset, nullptr,
                         0.0f, maxPing * 1.2f,
                         ImVec2(ImGui::GetContentRegionAvail().x, 60));
    }

    /* KB/s graph */
    if (s_kbHistoryCount > 1) {
        float maxKb = 0;
        for (int i = 0; i < s_kbHistoryCount; i++) {
            if (s_kbInHistory[i] > maxKb) maxKb = s_kbInHistory[i];
            if (s_kbOutHistory[i] > maxKb) maxKb = s_kbOutHistory[i];
        }
        if (maxKb < 1.0f) maxKb = 1.0f;

        ImGui::Separator();
        ImGui::TextUnformatted(langGetText(STR_DLGNETINFO_KBIN));
        ImGui::PlotLines("##kbin", s_kbInHistory, s_kbHistoryCount,
                         s_kbHistoryOffset, nullptr,
                         0.0f, maxKb * 1.2f,
                         ImVec2(ImGui::GetContentRegionAvail().x, 40));
        ImGui::TextUnformatted(langGetText(STR_DLGNETINFO_KBOUT));
        ImGui::PlotLines("##kbout", s_kbOutHistory, s_kbHistoryCount,
                         s_kbHistoryOffset, nullptr,
                         0.0f, maxKb * 1.2f,
                         ImVec2(ImGui::GetContentRegionAvail().x, 40));
    }
}

static void renderNetInfoPanel(ClientSim *cs) {
    if (!s_showNetInfo || s_popNetInfo.open) return;

    infoPanelSizeNext(360 * s_uiScale, 420 * s_uiScale);
    char title[128];
    snprintf(title, sizeof(title), "%s###netinfo", langGetText(STR_DLGNETINFO_TITLE));
    if (!ImGui::Begin(title, &s_showNetInfo)) {
        ImGui::End();
        return;
    }
    renderNetInfoContent(cs);
    ImGui::End();
}

/* -------------------------------------------------------
 * Game Info panel
 * ------------------------------------------------------- */
static void renderGameInfoContent(ClientSim *cs) {
    char mapName[256];
    mapName[0] = '\0';
    strcpy(mapName, clientSimGetMapName(cs));
    ImGui::Text("%s%s", langGetText(STR_DLGGAMEINFO_MAPNAME), mapName);
    if (strncmp(mapName, "rand_", 5) == 0) {
        ImGui::SameLine();
        if (ImGui::SmallButton(langGetText(STR_DLGGAMEINFO_COPYSEED))) {
            SDL_SetClipboardText(mapName + 5);
        }
        imguiHandOnHover();
    }
    {
        MessageArgs args = {};
        args.number = (int)clientSimGetNumPlayers(cs);
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGGAMEINFO_NUMPLAYERS, &args));
    }

    gameType gt = clientSimGetGameType(cs);
    langid gtStr = STR_DLGGAMEINFO_STRICT;
    if      (gt == gameOpen)       gtStr = STR_DLGGAMEINFO_OPEN;
    else if (gt == gameTournament) gtStr = STR_DLGGAMEINFO_TOURN;
    else if (gt == gameScripted)   gtStr = STR_DLGGAMEINFO_SCRIPTED;
    ImGui::Text("%s%s", langGetText(STR_DLGGAMEINFO_GAMETYPE), langGetText(gtStr));

    ImGui::Text("%s%s", langGetText(STR_DLGGAMEINFO_HIDDENMINES),
                clientSimGetAllowHiddenMines(cs) ? langGetText(STR_YES) : langGetText(STR_NO));

    aiType ai = clientSimGetAiType(cs);
    langid aiStr = STR_NO;
    if      (ai == aiYes)          aiStr = STR_YES;
    else if (ai == aiYesAdvantage) aiStr = STR_DLGGAMEINFO_AIADV;
    else if (ai == aiFull)         aiStr = STR_DLGGAMEINFO_FULLADV;
    ImGui::Text("%s %s", langGetText(STR_DLGGAMEINFO_AILABEL), langGetText(aiStr));

    long timeLeft = clientSimGetGmeLength(cs);
    if (timeLeft == UNLIMITED_GAME_TIME) {
        ImGui::Text("%s %s", langGetText(STR_DLGGAMEINFO_TIMELIMIT),
                    langGetText(STR_DLGGAMEINFO_UNLIMITED));
    } else {
        long mins = timeLeft;
        mins /= 50;   /* GAME_NUMGAMETICKS_SEC = (1000/20) */
        mins /= 60;   /* NUM_SECONDS_MINUTE */
        mins++;       /* round up */
        MessageArgs args = {};
        args.number = (int)mins;
        ImGui::TextUnformatted(langGetTextFmt(STR_DLGGAMEINFO_TIMEREMAINING, &args));
    }

    /* The server's visibility rules: the name of the set they add up to,
     * then the six settings behind it, each drawn by the same helper the
     * lobby's header line and its Details table use. Read-only, and shown
     * here so a player can check them without opening the lobby. The row
     * labels come from the lobby form and carry no punctuation, so the
     * colon is supplied here. */
    {
        VisibilitySettings vis;
        memset(&vis, 0, sizeof(vis));
        for (int c = 0; c < (int)VIEW_CATEGORY_COUNT; c++) {
            /* The lobby-settings decoder mirrors the policy byte as it
             * arrives, so a value outside the enum can reach here. Fall
             * back to the wire default rather than name a mode this build
             * has no word for. */
            int policy = (int)clientSimGetViewPolicy(cs, (ViewCategory)c);
            if (policy < (int)viewPolicyAlways || policy > (int)viewPolicyOff) {
                policy = (int)viewPolicyAlways;
            }
            vis.policy[c]    = (uint8_t)policy;
            vis.decaySecs[c] = clientSimGetViewDecaySecs(cs, (ViewCategory)c);
        }
        vis.classicMode    = clientSimGetClassicMode(cs);
        vis.overviewWindow = clientSimGetOverviewWindow(cs);
        vis.lineOfSight    = clientSimGetLineOfSight(cs);
        vis.alliesInTrees  = clientSimGetAlliesInTrees(cs);
        vis.positionalSound = clientSimGetPositionalSound(cs);

        VisibilityPreset preset = visibilityPresetMatch(&vis);
        ImGui::Text("%s: %s", langGetText(STR_DLGLOBBY_VISIBILITY_LBL),
                    langGetText(visibilityPresetNameId(preset)));
        /* What the name means, the same sentence the lobby's dropdown puts
         * on its entry for that set. A set that is none of them has no
         * sentence to give, so it is described by what it holds. */
        if (ImGui::IsItemHovered()) {
            if (preset != visibilityPresetCustom) {
                ImGui::SetTooltip("%s",
                                  langGetText(visibilityPresetDescId(preset)));
            } else {
                char line[192];
                lobbyVisibilityDetailsLine(&vis, line, sizeof(line));
                ImGui::SetTooltip("%s", line);
            }
        }
        for (int vc = 0; vc < LOBBY_VIS_COLUMN_COUNT; vc++) {
            ImGui::Text("%s:", langGetText(lobbyVisibilityColumnLabelId(vc)));
            ImGui::SameLine();
            lobbyRenderVisibilityColumn(&vis, vc, s_uiScale);
        }
    }
}

static void renderGameInfoPanel(ClientSim *cs) {
    if (!s_showGameInfo || s_popGameInfo.open) return;

    infoPanelSizeNext(320 * s_uiScale, 200 * s_uiScale);
    char title[128];
    snprintf(title, sizeof(title), "%s###gameinfo", langGetText(STR_DLGGAMEINFO_TITLE));
    if (!ImGui::Begin(title, &s_showGameInfo)) {
        ImGui::End();
        return;
    }
    renderGameInfoContent(cs);
    ImGui::End();
}

/* -------------------------------------------------------
 * Brain settings window
 * Renders a modal window listing all settings returned by
 * brain.settings().  Called each frame when open.
 * ------------------------------------------------------- */
static void renderBrainSettingsWindow(void) {
    if (!s_brainSettingsOpen) return;

    ImGui::SetNextWindowSize(ImVec2(dialogFontW(380.0f), 0), ImGuiCond_Always);
    char title[128];
    snprintf(title, sizeof(title), "%s###brainsettings", langGetText(STR_BRAINSETTINGS_TITLE));
    if (!ImGui::Begin(title, &s_brainSettingsOpen,
                      ImGuiWindowFlags_NoResize)) {
        ImGui::End();
        return;
    }

    if (s_brainSettings == nullptr || s_brainSettingsCount == 0) {
        ImGui::TextDisabled("%s", langGetText(STR_BRAINSETTINGS_NONE));
        ImGui::End();
        return;
    }

    for (int i = 0; i < s_brainSettingsCount; i++) {
        LuaBrainSetting *s = &s_brainSettings[i];
        bool changed = false;

        ImGui::PushID(i);
        switch (s->type) {
          case LUA_BRAIN_SETTING_BOOL: {
            bool v = s->value.b;
            if (ImGui::Checkbox(s->label, &v)) {
                s->value.b = v;
                changed = true;
            }
            break;
          }
          case LUA_BRAIN_SETTING_INT: {
            int v = s->value.i;
            bool hasRange = (s->range_min != 0.0f || s->range_max != 0.0f);
            if (hasRange) {
                if (ImGui::SliderInt(s->label, &v,
                                     (int)s->range_min, (int)s->range_max)) {
                    s->value.i = v;
                    changed = true;
                }
            } else {
                if (ImGui::InputInt(s->label, &v)) {
                    s->value.i = v;
                    changed = true;
                }
            }
            break;
          }
          case LUA_BRAIN_SETTING_FLOAT: {
            float v = s->value.f;
            bool hasRange = (s->range_min != 0.0f || s->range_max != 0.0f);
            if (hasRange) {
                if (ImGui::SliderFloat(s->label, &v, s->range_min, s->range_max)) {
                    s->value.f = v;
                    changed = true;
                }
            } else {
                if (ImGui::InputFloat(s->label, &v, 0.0f, 0.0f, "%.3f")) {
                    s->value.f = v;
                    changed = true;
                }
            }
            break;
          }
          case LUA_BRAIN_SETTING_STRING: {
            if (ImGui::InputText(s->label, s->value.s, sizeof(s->value.s),
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
                changed = true;
            }
            break;
          }
        }
        ImGui::PopID();

        if (changed) {
            luaBrainSetSetting(s);
        }
    }

    ImGui::End();
}

/* Bring the desktop Send Message pop-out to the front and put the caret in
 * its input box, with any draft text already there selected so typing
 * replaces it.
 *
 * Deliberately not a toggle. Players open the pop-out, click back into the
 * game window to keep playing, then press Ctrl+M again expecting the message
 * box — but the key press lands on the main window, so a toggle hides the
 * pop-out instead of raising it. Every desktop entry point (Ctrl+M, the
 * Players menu item, windowShowSendMessages(wsrOpen), the mac menu bar)
 * reaches this — directly, or via sdl3ImguiShowSendMsg where the caller must
 * also honour controller mode — so the window comes forward however it was
 * asked for.
 * Closing is the pop-out's own close box or Escape.
 *
 * Deliberately does not touch s_sendMsgCooldownEnd. Opening is not a reason
 * to hand back an early Send button: clearing it here would let a player
 * send, close the pop-out and re-press Ctrl+M to skip the remainder of
 * SEND_MSG_WAIT_MS. The cooldown is short and expires on its own. */
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
static void sendMsgPopOutShow(void) {
    /* popOutCreate re-shows and raises a window it created earlier, so this
     * one call covers both the first open and a raise from behind the game. */
    if (!popOutCreate(&s_popSendMsg, langGetText(STR_MENU_SEND_MESSAGE), 400, 200, 0))
        return;
    s_sendMsgFocusInput = true;
    s_closeMenuPopups   = true;
}
#endif

/* -------------------------------------------------------
 * Send Message panel
 * Mirrors dialogMessages.c: radio buttons for recipient,
 * text input, a "Sending to N players" counter, and a
 * Send button with a 2-second cooldown after each send.
 * ------------------------------------------------------- */

/* True while the in-window Send Message panel is ImGui's focused window. Game
   keys stay with the panel for as long as it holds focus, not only while its
   box holds the caret: the box lets go of the caret for a frame on every
   Enter, and the game reads its keys by polling the keyboard, so keys still
   held then reached the game (Enter bound to gunsight-shorter shortened the
   gunsight with each message). A click on the map drops the focus and hands
   the keys back. */
static bool s_sendMsgPanelFocused = false;

/* The controller message box closes on the Enter that sends, so that Enter is
   still down when the game next reads the keyboard. The game reads it as up
   until the player lets go. */
static void sendMsgSwallowEnter(void) {
    const bool *held = SDL_GetKeyboardState(NULL);
    if (!held) return;
    if (held[SDL_SCANCODE_RETURN])   inputSwallowKeyUntilRelease((int)SDL_SCANCODE_RETURN);
    if (held[SDL_SCANCODE_KP_ENTER]) inputSwallowKeyUntilRelease((int)SDL_SCANCODE_KP_ENTER);
}

static void renderSendMsgContent(ClientSim *cs) {
    /* Recipient radio buttons */
    ImGui::RadioButton(langGetText(STR_DLGMSG_ALLPLAYERS),  &s_sendMsgRecipient, kSendAll);
    ImGui::SameLine();
    ImGui::RadioButton(langGetText(STR_DLGMSG_ALLALLIES),   &s_sendMsgRecipient, kSendAllies);
    ImGui::SameLine();
    ImGui::RadioButton(langGetText(STR_DLGMSG_NEARBY),      &s_sendMsgRecipient, kSendNearby);
    ImGui::SameLine();
    ImGui::RadioButton(langGetText(STR_DLGMSG_SELECTION),   &s_sendMsgRecipient, kSendSelected);

    /* "Sending to N player(s)" label */
    int numSend = 0;
    switch (s_sendMsgRecipient) {
        case kSendAll:      numSend = (int)clientSimGetNumPlayers(cs);     break;
        case kSendAllies:   numSend = clientSimGetNumAllies(cs);              break;
        case kSendNearby:   numSend = clientSimGetNumNearbyTanks(cs);         break;
        case kSendSelected: numSend = clientSimGetNumCheckedPlayers(cs);      break;
    }
    {
        MessageArgs args = {};
        args.number = numSend;
        ImGui::TextDisabled("%s", langGetTextFmt(
            numSend == 1 ? STR_DLGMSG_SENDPLAYER : STR_DLGMSG_SENDPLAYERS, &args));
    }

    /* Text input — capped by the buffer size to 128 bytes of content
     * (matches the chat wire payload). For CJK that's ~42 visible chars
     * (3 bytes each); for ASCII it's 128. */
    /* Auto-focus on window appear or when Ctrl+M re-pressed */
    bool wantSelectAll = false;
    if (s_sendMsgFocusInput) {
        s_sendMsgFocusFrames = 2;
        s_sendMsgFocusInput = false;
    }
    if (ImGui::IsWindowAppearing() || s_sendMsgFocusFrames > 0) {
        ImGui::SetWindowFocus();
        ImGui::SetKeyboardFocusHere(0);
        wantSelectAll = true;
        if (s_sendMsgFocusFrames > 0) s_sendMsgFocusFrames--;
    }
    ImGui::SetNextItemWidth(-1.0f);
    if (s_sendMsgHideNav)
        ImGui::GetCurrentWindow()->DC.NavHideHighlightOneFrame = true;
    bool pressedEnter = ImGui::InputText("##msg", s_sendMsgBuf, sizeof(s_sendMsgBuf),
                                         ImGuiInputTextFlags_EnterReturnsTrue);
    if (s_sendMsgHideNav) {
        ImGui::GetCurrentContext()->NavCursorVisible = false;
        if (ImGui::IsItemActive()) s_sendMsgHideNav = false;
    }
    if (wantSelectAll) {
        if (ImGuiInputTextState *state = ImGui::GetInputTextState(ImGui::GetItemID()))
            state->SelectAll();
    }
    /* A click on the map takes the caret out of the box but leaves this
       window focused: ImGui drops focus on a click over no window only when
       no item is active, and the box was active when the click came. Space
       is ImGui's keyboard activate key, so the next Space put the caret
       back in the box and the player found themselves typing. Drop the
       focus as ImGui would have. */
    if (ImGui::IsItemDeactivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        GImGui->HoveredWindow == nullptr) {
        s_clearNavFocus = true;
    }

    /* Send button with cooldown */
    bool inCooldown = (s_sendMsgCooldownEnd != 0 &&
                       SDL_GetTicks() < s_sendMsgCooldownEnd);
    if (inCooldown) ImGui::BeginDisabled();
    bool doSend = ImGui::Button(langGetText(STR_DLGMSG_BUTTON)) || (!inCooldown && pressedEnter);
    imguiHandOnHover();
    if (inCooldown) ImGui::EndDisabled();

    if (doSend && s_sendMsgBuf[0] != '\0') {
        switch (s_sendMsgRecipient) {
            case kSendAll:      clientSimSendMessageAllPlayers(cs, s_sendMsgBuf);  break;
            case kSendAllies:   clientSimSendMessageAllAllies(cs, s_sendMsgBuf);   break;
            case kSendNearby:   clientSimSendMessageAllNearby(cs, s_sendMsgBuf);   break;
            case kSendSelected: clientSimSendMessageAllSelected(cs, s_sendMsgBuf); break;
        }
        s_sendMsgCooldownEnd = SDL_GetTicks() + SEND_MSG_WAIT_MS;
#if BOLO_MOBILE
        /* On mobile's touch layout, close the dialog after sending via Enter.
           The iPad's desktop layout keeps it open, as the desktop does. */
        if (uiModeIsTablet()) {
            if (pressedEnter) {
                s_showSendMsg = false;
                dialogDismissKeyboard(s_window);
            }
        } else {
            s_sendMsgFocusInput = true;
            s_sendMsgHideNav = true;
        }
#else
        s_sendMsgFocusInput = true;
        s_sendMsgHideNav = true;
#endif
    } else if (pressedEnter) {
        /* Enter that sends nothing, in the cooldown or with the box empty,
           still takes the caret out of the box. Put it back where a send
           would, so the player can carry on typing. */
#if BOLO_MOBILE
        if (!uiModeIsTablet())
#endif
        {
            s_sendMsgFocusInput = true;
            s_sendMsgHideNav = true;
        }
    }
}

static void renderSendMsgPanel(ClientSim *cs) {
    if (!s_showSendMsg || s_popSendMsg.open) return;

    if (uiModeIsTablet()) {
        ImGuiIO &io = ImGui::GetIO();
        float w = io.DisplaySize.x * 0.8f;
        ImGui::SetNextWindowSize(ImVec2(w, 0), ImGuiCond_Always);
#if BOLO_MOBILE
        /* Position near the top so the soft keyboard doesn't cover it */
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 8.0f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.0f));
#else
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
#endif
    } else {
        ImGui::SetNextWindowSize(ImVec2(350 * s_uiScale, 0), ImGuiCond_FirstUseEver);
    }
    bool *pOpen = uiModeIsTablet() ? nullptr : &s_showSendMsg;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize;
    if (uiModeIsTablet()) flags |= ImGuiWindowFlags_NoCollapse;
    char title[128];
    snprintf(title, sizeof(title), "%s###sendmsg", langGetText(STR_DLGMSG_TITLE));
    bool expanded = ImGui::Begin(title, pOpen, flags);
    s_sendMsgPanelFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (!expanded) {
        ImGui::End();
        return;
    }
    renderSendMsgContent(cs);
    ImGui::End();
}

/* Controller-mode message entry: a simplified modal that sends to all
 * players (no recipient picker) with just a text field + Send and a
 * B/Escape cancel.  Replaces the pop-out / in-window dialog when
 * uiShouldUseControllerMode() — see sdl3ImguiShowSendMsg.  Lives in the
 * main ImGui context so it picks up gamepad nav and the Steam OSK. */
static void renderCtrlSendMsg(ClientSim *cs) {
    char title[128];
    snprintf(title, sizeof(title), "%s###ctrlsendmsg", langGetText(STR_DLGMSG_TITLE));

    if (s_pendingCtrlSendMsg) {
        ImGui::OpenPopup(title);
        s_pendingCtrlSendMsg = false;
        s_showCtrlSendMsg    = true;
        s_sendMsgFocusInput  = true;
    }
    if (!s_showCtrlSendMsg) return;

    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f,
                                   vp->Pos.y + vp->Size.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_AlwaysAutoResize;

    if (ImGui::BeginPopupModal(title, &s_showCtrlSendMsg, flags)) {
        /* ImGui's NavCancel does not auto-close modals, so detect B/Escape
           and close manually — checked before InputText() so the press
           closes rather than just reverting the edit.  On the Steam Input
           path B arrives as Escape. */
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
            s_showCtrlSendMsg = false;
            ImGui::EndPopup();
            return;
        }

        bool wantSelectAll = false;
        if (s_sendMsgFocusInput) { s_sendMsgFocusInput = false; wantSelectAll = true; }
        if (ImGui::IsWindowAppearing() || wantSelectAll) {
            ImGui::SetKeyboardFocusHere();
            wantSelectAll = true;
        }
        ImGui::SetNextItemWidth(dialogFontW(340.0f));
        bool pressedEnter = ImGui::InputText("##ctrlmsg", s_sendMsgBuf, sizeof(s_sendMsgBuf),
                                             ImGuiInputTextFlags_EnterReturnsTrue);
        if (pressedEnter) sendMsgSwallowEnter();
        if (wantSelectAll) {
            if (ImGuiInputTextState *st = ImGui::GetInputTextState(ImGui::GetItemID()))
                st->SelectAll();
        }

        bool inCooldown = (s_sendMsgCooldownEnd != 0 &&
                           SDL_GetTicks() < s_sendMsgCooldownEnd);
        if (inCooldown) ImGui::BeginDisabled();
        bool doSend = ImGui::Button(langGetText(STR_DLGMSG_BUTTON)) ||
                      (!inCooldown && pressedEnter);
        if (inCooldown) ImGui::EndDisabled();

        if (doSend && s_sendMsgBuf[0] != '\0') {
            clientSimSendMessageAllPlayers(cs, s_sendMsgBuf);
            s_sendMsgBuf[0] = '\0';
            ImGui::CloseCurrentPopup();
            s_showCtrlSendMsg = false;
        }

        ImGui::EndPopup();
    } else {
        s_showCtrlSendMsg = false;
    }
}

/* -------------------------------------------------------
 * Map Overview pop-out
 * ------------------------------------------------------- */
/* The camera readout the view hands out for a moment after the zoom or the
 * follow flag changes, in a box whose left edge is at x and whose top — or,
 * with anchorBottom, bottom — is at y. Drawn with the window draw list rather
 * than as a widget: the map image fills its window exactly, and anything that
 * added to the content would give it a scrollbar. The fade is the view's; the
 * box and the text take it together. Nothing is drawn once it is over. */
static void overviewDrawCameraNotice(OverviewView *view, const keyItems *keys,
                                     float x, float y, bool anchorBottom) {
    char  status[96];
    float alpha = 0.0f;
    if (!overviewViewCameraNotice(view, keys, status, sizeof(status), &alpha))
        return;
    const float pad = 4.0f;
    ImVec2 textSize = ImGui::CalcTextSize(status);
    float  boxH     = textSize.y + pad * 2.0f;
    float  top      = anchorBottom ? y - boxH : y;
    ImVec2 boxMin(x, top);
    ImVec2 boxMax(x + textSize.x + pad * 2.0f, top + boxH);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(boxMin, boxMax,
                      IM_COL32(0, 0, 0, (int)(160.0f * alpha)));
    dl->AddText(ImVec2(boxMin.x + pad, boxMin.y + pad),
                IM_COL32(230, 230, 230, (int)(255.0f * alpha)), status);
}

static void renderMapOverviewContent(ClientSim *cs) {
    SDL_Texture *tex  = overviewViewGetTexture(s_overviewView);
    int          texW = 0;
    int          texH = 0;
    overviewViewGetSize(s_overviewView, &texW, &texH);
    if (!tex || texW <= 0 || texH <= 0) return;

    /* Drawn at the offscreen's own size, which is the size it was rendered
       at, so the blit is 1:1 and point sampling has no fractional scale to
       fight. */
    ImVec2 imgMin = ImGui::GetCursorScreenPos();
    imguiPushNearestSampling();
    ImGui::Image((ImTextureID)tex, ImVec2((float)texW, (float)texH));
    imguiPopNearestSampling();

    /* An InvisibleButton over the image rect takes the right-drag as an
       active item, so dragging with the right button pans the map instead of
       moving the window, and gives the input handler its hover test. The left
       button is left unclaimed on purpose — it builds at the square under the
       pointer, and an active item would swallow the click. */
    ImGui::SetCursorScreenPos(imgMin);
    ImGui::SetNextItemAllowOverlap();
    /* NoNav, or the pop-out hands the item keyboard focus: it is the only
       nav-able thing in that window, so ImGui hands it NavId the moment the
       window is focused, and Space — the nav activate key, and the usual
       Shoot binding — makes it the active item. The pan above keys off the
       item being active, so holding fire while the pointer crosses the
       overview dragged the map about. */
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("##OverviewPan", ImVec2((float)texW, (float)texH),
                           ImGuiButtonFlags_MouseButtonRight);
    ImGui::PopItemFlag();
    /* The live bindings, so a key the player has bound to an in-game action
       drives the tank and does nothing to the overview. Fetched each frame —
       Key Setup can change them while the pop-out is open. */
    keyItems keys;
    windowGetKeys(&keys);
    overviewViewHandleInput(s_overviewView, ImGui::IsItemHovered(),
                            texW, texH, cs, &keys, false);

    /* Persist zoom and follow the moment the player changes either. The
       comparison is exact on purpose: the stored zoom came out of the same
       ladder table it is being compared against, so equal values are
       bit-identical and there is no drift for an epsilon to absorb. */
    OverviewCamera *cam = overviewViewCamera(s_overviewView);
    if (cam) {
        float zoom = overviewCameraZoomScale(cam);
        if (zoom != gameFrontOverviewZoom ||
            cam->follow != gameFrontOverviewFollow) {
            gameFrontOverviewZoom   = zoom;
            gameFrontOverviewFollow = cam->follow;
            gameFrontSaveWindowSettings();
        }
    }

    /* The zoom and follow readout, bottom-left of the map while it lasts. */
    overviewDrawCameraNotice(s_overviewView, &keys, imgMin.x,
                             imgMin.y + (float)texH, true);
}

#ifdef __EMSCRIPTEN__
/* True while the web's overview window is on screen: asked for, a game
   running, and the full screen map not up — that draws the same map itself. */
static bool mapOverviewPanelShown(ClientSim *cs) {
    return s_showMapOverviewPanel && !sdl3DrawIsOverviewInWindow() &&
           cs != nullptr && clientSimIsRunning(cs);
}

/* Draw the map into the view's offscreen on the main renderer, at the size
   the window's content region had last frame. Called before the main ImGui
   frame is built, for the reason the pop-out's render gives: the target
   switch does not belong in the middle of a draw list. The tile sheet and
   crosshair are the main renderer's own, and the target found on entry is
   put back, since the view's render always leaves the window's. */
static void mapOverviewPanelRenderOffscreen(ClientSim *cs) {
    if (!mapOverviewPanelShown(cs)) return;
    if (s_mapOverviewPanelW <= 0 || s_mapOverviewPanelH <= 0) return;
    if (!s_overviewView) {
        s_overviewView = overviewViewCreate();
        /* Same one-off camera restore as the pop-out's. */
        OverviewCamera *cam = overviewViewCamera(s_overviewView);
        if (cam) {
            overviewCameraSetZoomScale(cam, gameFrontOverviewZoom);
            cam->follow = gameFrontOverviewFollow;
        }
    }
    if (!s_overviewSnapshot) {
        s_overviewSnapshot = overviewSnapshotCreate();
    }
    SDL_Texture *ovCross = overviewEnsureCrosshair(s_renderer);
    /* Only the fill under the lock, as for the pop-out. */
    clientMutexWaitFor();
    clientSimFillOverviewSnapshot(cs, s_overviewSnapshot);
    clientMutexRelease();
    /* The main renderer's padded sprite copy goes with its sheet, as it
       does for the full screen map. */
    const SpriteAtlas *ovAtlas = nullptr;
    SDL_Texture *ovSprites = sdl3DrawGetSpritesTexture(&ovAtlas);
    SDL_Texture *prevTarget = SDL_GetRenderTarget(s_renderer);
    overviewViewRenderOffscreen(s_overviewView, s_renderer,
                                sdl3DrawGetTilesTexture(),
                                sdl3DrawGetSheetScale(),
                                ovSprites, ovAtlas, ovCross,
                                s_mapOverviewPanelW, s_mapOverviewPanelH,
                                s_overviewSnapshot, false);
    SDL_SetRenderTarget(s_renderer, prevTarget);
}

/* The overview window inside the canvas. Movable and resizable; the close
   box is an explicit close, so it stays shut for the next game. Neither the
   position nor the size is saved. No scrolling: while the window is being
   resized the image is a frame behind the content region, and the wheel
   belongs to the map. */
static void renderMapOverviewPanel(ClientSim *cs) {
    if (!mapOverviewPanelShown(cs)) return;
    ImGuiIO &io = ImGui::GetIO();
    float w = (float)gameFrontOverviewW;
    float h = (float)gameFrontOverviewH;
    if (w > io.DisplaySize.x * 0.6f) w = io.DisplaySize.x * 0.6f;
    if (h > io.DisplaySize.y * 0.6f) h = io.DisplaySize.y * 0.6f;
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_FirstUseEver);
    char title[128];
    SDL_snprintf(title, sizeof(title), "%s###mapoverview",
                 langGetText(STR_MENU_MAP_OVERVIEW));
    bool open = true;
    /* The map fills the window edge to edge, as in the pop-out. */
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    bool visible = ImGui::Begin(title, &open,
                                ImGuiWindowFlags_NoCollapse |
                                ImGuiWindowFlags_NoScrollbar |
                                ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (visible) {
        ImVec2 avail = ImGui::GetContentRegionAvail();
        s_mapOverviewPanelW = (int)avail.x;
        s_mapOverviewPanelH = (int)avail.y;
        renderMapOverviewContent(cs);
    }
    ImGui::End();
    if (!open) mapOverviewClose();
}
#endif

/* -------------------------------------------------------
 * In-window Map Overview
 * ------------------------------------------------------- */
/* Is the pointer inside a HUD rectangle? The layout's coordinates are relative
 * to the map rect, so the caller passes the rect's origin and this shifts them
 * into the window coordinates ImGui reports the mouse in — the same shift the
 * blit applies. */
static bool overviewHudRectHit(ImVec2 mouse, float originX, float originY,
                               float x, float y, float w, float h) {
    float left = originX + x;
    float top  = originY + y;
    return mouse.x >= left && mouse.x < left + w &&
           mouse.y >= top  && mouse.y < top + h;
}

/* The input half of the in-window mode: sdl3draw.c has already rendered the
 * map and blitted it to the window this frame, so this only has to put the pan
 * item and the status strip over exactly the rect it blitted to. Submitted at
 * the start of the frame so it sits at the back of the z-order and never takes
 * a click from a panel or dialog on top of it. */
static void renderOverviewInWindow(ClientSim *cs) {
#if defined(__EMSCRIPTEN__)
    s_webFramePointerOnScene = false;
#endif
    /* The 3D view in the classic window's play field takes its input here
       too, over the play field alone. */
    const bool inClassic = sdl3DrawIsScene3dInClassic();
    if (!sdl3DrawIsOverviewInWindow() && !inClassic) return;

    /* Cleared before anything can bail out below, and set again once the map
       really is up: a frame that never gets as far as the hit-test must not
       leave the ping pie pointing at a surface that is no longer there. */
    pingOverlayClearSurface();

    OverviewView *view = sdl3DrawOverviewInWindowView();
    if (!view) return;
    float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
    if (inClassic ? !sdl3DrawGetScene3dClassicRect(&rx, &ry, &rw, &rh)
                  : !sdl3DrawGetOverviewInWindowRect(&rx, &ry, &rw, &rh)) {
        return;
    }

    /* Cleared here rather than only set below, so a frame that never reaches
       the hit-test cannot leave a panel stuck faded up under a pointer that
       has gone. */
    sdl3DrawSetHudPanelHover(false, false, false);

#if BOLO_MOBILE
    /* The iOS tablet layout draws the map inside its game view, and the tablet
       overlay drives it by touch and draws its camera readout
       (sdl3imgui_tablet.cpp). No pan item and no HUD hit-test here: every
       touch also arrives as a left click, which the desktop input below would
       turn into a build. */
    if (uiModeIsTablet()) return;
#endif

    ImGui::SetNextWindowPos(ImVec2(rx, ry));
    ImGui::SetNextWindowSize(ImVec2(rw, rh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    bool open = ImGui::Begin("##OverviewInWindow", nullptr,
                             ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoBringToFrontOnFocus |
                             ImGuiWindowFlags_NoNavInputs |
                             ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();

    /* Submitting this first is not what puts it at the back. ImGui files a
       window carrying NoBringToFrontOnFocus at the back of the display order
       once, when it is created, and never re-sorts by submission order after
       that — so a window carrying the same flag that is created later ends up
       behind this one. The vote widgets and the alliance request are exactly
       that, and behind a window covering the whole screen they still draw but
       every click on them hit-tests to the map. Pushing this back each frame
       is what actually makes it the bottom window. */
    ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());

    if (open) {
        /* Same split as the pop-out: the item claims the right button so a
           right-drag pans, and leaves the left one unclaimed so a click still
           reaches the overview's build path. */
        ImGui::SetNextItemAllowOverlap();
        /* NoNav for the reason the pop-out's item carries it: a keyboard
           activation of the pan item turns Shoot into a map drag. */
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##OverviewInWindowPan", ImVec2(rw, rh),
                               ImGuiButtonFlags_MouseButtonRight);
        ImGui::PopItemFlag();
        bool hovered = ImGui::IsItemHovered();

        /* A left click on the map is a click on the game, so it takes the
           focus away from any panel, as a click over no window does. ImGui
           does not do it here: it leaves the focus alone whenever an item is
           under the pointer, and the pan item covers the whole map. Without
           this a focused Send Message panel kept the keys after the player
           clicked back onto the map. */
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            s_clearNavFocus = true;
        }

        /* The HUD is blitted over the map by sdl3draw.c rather than submitted
           as ImGui items, so the pan item still spans it. Hit-test the three
           backing rectangles here and hold the pointer back from the view over
           them: a click on a panel must not build at the map square
           underneath, and hovered = false also hands the OS pointer back, so
           an arrow shows over the chrome instead of the game crosshair. A
           right-drag that began on the map keeps panning either way — that
           path keys off the item being active, not hovered. */
        OverviewHudLayout hud;
        bool haveHud    = sdl3DrawGetOverviewHudLayout(&hud);
        /* Where the vote and alliance panels go while this frame is up
           (autoPanelComputeAnchors): over the status column, or against the
           frame's right side where there is no column. */
        if (!inClassic) s_fullFrameAnchor.frame = ImGui::GetFrameCount();
        s_fullFrameAnchor.y     = ry + (haveHud ? hud.columnY : 0.0f);
        if (haveHud && hud.columnW > 0.0f) {
            s_fullFrameAnchor.xl = rx + hud.columnX;
            s_fullFrameAnchor.xr = rx + hud.columnX + hud.columnW;
        } else {
            s_fullFrameAnchor.xr = rx + rw;
            s_fullFrameAnchor.xl = s_fullFrameAnchor.xr - 200.0f;
            if (s_fullFrameAnchor.xl < rx) s_fullFrameAnchor.xl = rx;
        }
        bool overBuild  = false;
        bool overStatus = false;
        bool overNews   = false;
        ImVec2 mouse    = ImGui::GetMousePos();
        if (haveHud) {
            overBuild = overviewHudRectHit(mouse, rx, ry, hud.buildX, hud.buildY,
                                           hud.buildW, hud.buildH);
            overStatus = overviewHudRectHit(mouse, rx, ry,
                                            hud.columnX, hud.columnY,
                                            hud.columnW, hud.columnH);
            overNews = overviewHudRectHit(mouse, rx, ry,
                                          hud.newswireX, hud.newswireY,
                                          hud.newswireW, hud.newswireH);
        }
        bool overHud = overBuild || overStatus || overNews;

        /* The same three hits drive the fade in sdl3draw.c, so a panel the
           pointer is resting on comes up solid to be read. Qualified by
           `hovered`, which is false when a dialog or a vote widget is over the
           map there: the pointer is on that, not on the HUD under it. */
        sdl3DrawSetHudPanelHover(hovered && overStatus, hovered && overBuild,
                                 hovered && overNews);

        /* The build items and the microphone are the only interactive parts
           of the HUD; a click anywhere else on it is simply swallowed. For
           the build items only the sim is told, as
           the classic hit-test in sdl3DrawHandleEvent does; sdl3DrawMainScreen
           reads the selection back from it on the next frame, so the indent
           drawn into the HUD slice follows the new selection. */
        if (overBuild && cs && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            for (int i = 0; i <= (int)BsMine; i++) {
                float ix = 0.0f, iy = 0.0f, iw = 0.0f, ih = 0.0f;
                if (!overviewHudBuildItemRect(&hud, i, &ix, &iy, &iw, &ih)) break;
                if (!overviewHudRectHit(mouse, rx, ry, ix, iy, iw, ih)) continue;
                buildSelect picked = (buildSelect)i;
                if (picked != clientSimGetCurrentBuildSelect(cs)) {
                    clientMutexWaitFor();
                    clientSimSetCurrentBuildSelect(cs, picked);
                    clientMutexRelease();
                }
                break;
            }
        }

#if defined(WINBOLO_VOICE)
        /* A click on the microphone indicator mutes or unmutes the player's
           own microphone, the same toggle the mute key makes. The element has
           no width on a frame that drew no indicator (voice off, or a
           connection that carries none), so nothing answers there. Qualified
           by `hovered` so a click on a dialog lying over the indicator stays
           with the dialog. */
        if (hovered && overStatus &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const OverviewHudElement *micEl = &hud.el[OVERVIEW_HUD_VOICE];
            if (micEl->dstW > 0.0f &&
                overviewHudRectHit(mouse, rx, ry, micEl->dstX, micEl->dstY,
                                   micEl->dstW, micEl->dstH)) {
                voiceSetSelfMuted(!voiceIsSelfMuted());
            }
        }
#endif

#if defined(__EMSCRIPTEN__)
        /* The web's 3D picture in the map's place takes its own pointer and
           keys (src/wasm/web3d.c): the map's pan, zoom, readout and ping
           surface mean nothing under it. The pointer is the picture's where
           it is on the frame and off the panels. */
        if (web3dPictureUp()) {
            s_webFramePointerOnScene = hovered && !overHud;
            overviewViewReleaseCursor(view);
            ImGui::End();
            return;
        }
#endif

#if defined(WINBOLO_SCENE3D)
        /* Zoomed out past the 3D view's furthest, the full screen map has
           the pointer and the keys from the start of the fade, and the 3D
           view has them back from the end of the fade the other way
           (s_view3dMap). */
        bool scene3d = sdl3DrawIsScene3d();
        bool mapHasInput = scene3d &&
                           scene3dHandoverMapHasInput(&s_view3dMap.h);
        if (scene3d && mapHasInput != s_view3dMap.mapHadInput) {
            view3dMapPassInput(mapHasInput, rx, ry, rw, rh);
            s_view3dMap.mapHadInput = mapHasInput;
        }
        /* The 3D view is on the frame in the map's place, and takes its own
           input: the map's pan, zoom and readout mean nothing to it, and it
           records its own surface for the ping pie (view3dInput). */
        if (scene3d && !mapHasInput) {
            /* The corner map's side: the player's choice, held to what this
               scene allows. It is left out near straight above, where the
               scene is itself a map round the tank. */
            float insetSize = scene3dInsetClampSize(gameFrontView3dInsetSize,
                                                    rw, rh);
            /* Under the build strip where there is one, and in the bottom
               left corner where there is not. */
            float insetTop = haveHud
                ? ry + hud.buildY + hud.buildH + 10.0f
                : ry + rh - insetSize - 10.0f;
            /* The part of the scene no panel covers, as left, top, right
               and bottom from the scene's corner: the build strip is on the
               left, the status column on the right and the newswire along
               the bottom. */
            float clear[4] = { 0.0f, 0.0f, rw, rh };
            SDL_zeroa(s_view3dPanel);
            if (haveHud) {
                float *b = s_view3dPanel[VIEW3D_PANEL_BUILD];
                float *c = s_view3dPanel[VIEW3D_PANEL_STATUS];
                float *n = s_view3dPanel[VIEW3D_PANEL_NEWSWIRE];
                b[0] = hud.buildX;    b[1] = hud.buildY;
                b[2] = hud.buildX + hud.buildW;       b[3] = hud.buildY + hud.buildH;
                c[0] = hud.columnX;   c[1] = hud.columnY;
                c[2] = hud.columnX + hud.columnW;     c[3] = hud.columnY + hud.columnH;
                n[0] = hud.newswireX; n[1] = hud.newswireY;
                n[2] = hud.newswireX + hud.newswireW; n[3] = hud.newswireY + hud.newswireH;
                if (hud.buildW > 0.0f) clear[0] = hud.buildX + hud.buildW;
                if (hud.columnW > 0.0f && hud.columnX > clear[0]) clear[2] = hud.columnX;
                if (hud.newswireH > 0.0f && hud.newswireY > 0.0f) clear[3] = hud.newswireY;
            }
            /* In a short window, or with a large corner map, the strip
               leaves no room under it above the newswire, and the map stands
               beside it, their bottoms level, though never above the top of
               the scene. The newswire is taken where the layout has it and
               not where its slide has it, so the map does not move as it
               comes and goes. */
            float insetLeft = rx + 10.0f;
            if (haveHud) {
                float newsTop = rh - hud.newswireH;
                if (insetTop + insetSize > ry + newsTop - 4.0f) {
                    insetLeft = rx + hud.buildX + hud.buildW + 10.0f;
                    insetTop  = ry + hud.buildY + hud.buildH - insetSize;
                    if (insetTop < ry + 4.0f) insetTop = ry + 4.0f;
                }
            }
            /* Once the player has dragged it, it stands where it was put,
               kept inside the scene. */
            if (gameFrontView3dInsetX >= 0.0f && gameFrontView3dInsetY >= 0.0f) {
                float x = gameFrontView3dInsetX, y = gameFrontView3dInsetY;
                if (x > rw - insetSize) x = rw - insetSize;
                if (y > rh - insetSize) y = rh - insetSize;
                insetLeft = rx + (x > 0.0f ? x : 0.0f);
                insetTop  = ry + (y > 0.0f ? y : 0.0f);
            }
            /* Nor in the classic window, whose play field is small and
               which has the overview window for the map. */
            /* Nor where the 3D picture is kept to the classic view's
               squares: the map is withheld there. */
            if (gameFrontView3dSlide >= 0.9f || inClassic ||
                sdl3DrawIsScene3dWindowed() ||
                scene3dHandoverActive(&s_view3dMap.h)) {
                insetSize = 0.0f;
            }
            /* First, so it lies under everything else over the scene, as
               the classic strip drawn before the overlay does. */
            view3dBuildStrip(haveHud ? &hud : nullptr, rx, ry, hovered);
            /* The camera readout where the full screen map has its own:
               just past the build strip, level with its top. */
            float noteX = haveHud ? rx + hud.buildX + hud.buildW + 8.0f : rx;
            float noteY = haveHud ? ry + hud.buildY : ry;
            view3dInput(cs, hovered && !overHud, rx, ry, rw, rh, insetLeft,
                        insetTop, insetSize, clear, noteX, noteY);
            ImGui::End();
            return;
        }
#endif

        /* The live bindings, fetched each frame — Key Setup can change them
           while the mode is up, and a key bound to an in-game action has to
           drive the tank rather than the map. */
        keyItems keys;
        windowGetKeys(&keys);
#if defined(WINBOLO_SCENE3D)
        int zoomBefore = overviewViewCamera(view)->zoomIndex;
        if (mapHasInput) {
            /* A frame drawn before the map had the pointer still has the
               3D view's strip, which only this draws. */
            view3dBuildStrip(haveHud ? &hud : nullptr, rx, ry, hovered);
            view3dMapInputBefore(view, (int)rw, (int)rh, &keys);
            zoomBefore = overviewViewCamera(view)->zoomIndex;
        }
#endif
        overviewViewHandleInput(view, hovered && !overHud,
                                (int)rw, (int)rh, cs, &keys, true);
#if defined(WINBOLO_SCENE3D)
        if (mapHasInput) view3dMapInputAfter(view, zoomBefore);
#endif

        /* The map the ping pie opens on this frame, recorded for the event
           hook — which runs before ImGui and so has no hover test of its own.
           The same hovered && !overHud the view itself is driven by, so a
           chord on a HUD panel is no more a ping than it is a build. */
        pingOverlaySetOverviewSurface(rx, ry, rw, rh, hovered && !overHud,
                                      overviewViewCamera(view),
                                      (int)rw, (int)rh);

        /* The zoom and follow readout along the top of the map while it
           lasts — the pop-out puts it bottom-left, but here the bottom of the
           window is where the newswire goes. The corner belongs to the build
           strip, so the readout starts just past it, level with its top. The
           gap matches the margin the strip itself keeps from the map's edge.
           With no HUD drawn there is nothing to clear and it sits in the
           corner. */
        float textX = rx;
        float textY = ry;
        if (haveHud) {
            const float hudGap = 8.0f;
            textX = rx + hud.buildX + hud.buildW + hudGap;
            textY = ry + hud.buildY;
        }
        overviewDrawCameraNotice(view, &keys, textX, textY, false);
    }
    ImGui::End();
}

/* Whether the local player may answer a given vote. Surrender votes are
   answerable only by members of the surrendering team (teamId); other vote
   kinds are open to all connected players. Thin wrapper over the shared
   rule in client_sim.c, which the newswire gate uses too — a non-member no
   longer even receives the state event, so this is now belt-and-braces for
   anything already mirrored. */
static bool localCanAnswerGameVote(ClientSim *cs,
                                   const ClientGameVoteSnapshot *snap) {
    return clientSimMayAnswerGameVote(cs, snap->kind, snap->teamId);
}

/* -------------------------------------------------------
 * Players panel (standalone window for tablet mode)
 * ------------------------------------------------------- */

static void renderPlayersContent(ClientSim *cs) {
    /* Selection helpers. The label says what the four buttons act on, which
     * their own words do not: "All" and "None" alone read as a filter over
     * the list rather than as what they are, a change to who is ticked.
     *
     * AlignTextToFramePadding because a button is a frame and a label is
     * not: without it the text sits on the line's top and the buttons hang
     * below it. The colon lives in the string, not here, so a language that
     * punctuates a label differently can say so. */
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(langGetText(STR_DLGPLAYERS_SELECT));
    ImGui::SameLine();
    if (ImGui::Button(langGetText(STR_DLGPLAYERS_ALL)))    clientSimCheckAllNonePlayers(cs, true);
    imguiHandOnHover();
    ImGui::SameLine();
    if (ImGui::Button(langGetText(STR_DLGPLAYERS_NONE)))   clientSimCheckAllNonePlayers(cs, false);
    imguiHandOnHover();
    ImGui::SameLine();
    if (ImGui::Button(langGetText(STR_DLGPLAYERS_ALLIES))) clientSimCheckAlliedPlayers(cs);
    imguiHandOnHover();
    ImGui::SameLine();
    if (ImGui::Button(langGetText(STR_DLGPLAYERS_NEARBY))) clientSimCheckNearbyPlayers(cs);
    imguiHandOnHover();

    ImGui::Separator();

    /* Who we are allied with, for the per-row indicator. Whether the two
     * alliance buttons are live is allianceActionState's answer, not this
     * loop's — see the block further down that asks it. */
    BYTE self = clientSimGetMyPlayerNum(cs);
    bool isAlly[MAX_PLAYERS] = {};
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (s_playerEnabled[i] && i != self) {
            isAlly[i] = clientSimIsPlayerAlly(cs, self, (BYTE)i);
        }
    }

    /* Outside the voice guard below: the counter columns' skull comes from
     * here too, and it is drawn in every build. Idempotent. */
    ensureWbnIconsLoaded();

#if defined(WINBOLO_VOICE)
    /* Who is producing voice right now. Derived locally from frames
     * arriving, so it only ever names players this client can actually
     * hear; read once for the whole panel rather than per row. */
    PlayerBitMap talkingMap = voiceGetTalkingMap();
#endif

    /* Collect enabled player indices */
    int enabledPlayers[MAX_PLAYERS];
    int enabledCount = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (s_playerEnabled[i]) {
            enabledPlayers[enabledCount++] = i;
        }
    }

    /* ── Live counter columns ────────────────────────────────────────
     * The end-of-round recap's counters, counted live and drawn on each
     * player's own row between the name and the ping: same columns, same
     * header art, minus damage dealt and builds, which no client-side
     * event carries. Single column only — two half-width columns cannot
     * hold a name and six numbers, so the tablet branch below keeps
     * drawing bare rows and the touch layout is a later slice's problem. */
    const bool showStats = !(uiModeIsTablet() && enabledCount > 1);

    /* One read of the counters per slot. A slot the sim has no stats for
     * reads as zeroes, so an enabled row still prints a full set of
     * numbers instead of dropping out of columns the row above has. */
    ClientPlayerStats slotStats[MAX_PLAYERS] = {};
    for (int i = 0; i < MAX_PLAYERS; i++) {
        const ClientPlayerStats *ps =
            cs ? clientSimGetPlayerStats(cs, (BYTE)i) : NULL;
        if (ps) slotStats[i] = *ps;
    }

    /* Column order is the recap's: kills, deaths, base captures, pill
     * captures, LGM kills, LGM deaths. */
    auto slotStatValue = [&](int slot, int c) -> unsigned {
        const ClientPlayerStats *p = &slotStats[slot];
        switch (c) {
            case 0:  return p->kills;
            case 1:  return p->deaths;
            case 2:  return p->baseCaptures;
            case 3:  return p->pillCaptures;
            case 4:  return p->lgmKills;
            default: return p->lgmDeaths;
        }
    };
    const langid statColStr[6] = {
        STR_DLGLOBBY_LASTROUND_COL_KILLS,
        STR_DLGLOBBY_LASTROUND_COL_DEATHS,
        STR_DLGLOBBY_LASTROUND_COL_BASE,
        STR_DLGLOBBY_LASTROUND_COL_PILL,
        STR_DLGLOBBY_LASTROUND_COL_LGMK,
        STR_DLGLOBBY_LASTROUND_COL_LGMD,
    };

    /* Rows the single-column list draws: every enabled slot, plus any slot
     * that is no longer enabled but still carries counters from this game.
     * A player who leaves keeps their line, blank, so nothing below them
     * moves up mid-round. The sim goes on counting a slot after its player
     * goes and zeroes every slot at the start of a game, so the counters
     * are the whole test — no extra state to keep and none to clear.
     *
     * Two consequences, neither of them fixed here:
     *  - a player who leaves having scored nothing leaves no gap, because
     *    nothing distinguishes their slot from one nobody ever used;
     *  - a new player taking that slot over inherits the previous
     *    occupant's numbers until the mid-game re-seed lands. */
    int panelRows[MAX_PLAYERS];
    bool panelRowBlank[MAX_PLAYERS];
    int panelRowCount = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) {
        bool blank = false;
        if (!s_playerEnabled[i]) {
            bool scored = false;
            for (int c = 0; c < 6 && !scored; c++)
                if (slotStatValue(i, c) != 0) scored = true;
            if (!scored) continue;
            blank = true;
        }
        panelRowBlank[panelRowCount] = blank;
        panelRows[panelRowCount++] = i;
    }

    /* Column widths, computed once for the whole panel rather than per row,
     * which is what makes the numbers line up down it: each column is as
     * wide as the widest number it will actually print this round or its
     * header sprite, whichever is more.
     *
     * Every sprite size below comes from atlasIconSizeFor, the same helper
     * the draw uses, rather than from the aspect arithmetic this used to
     * repeat. The sprites are snapped to whole multiples of their source, so
     * reserving a stretched-to-the-line width here would no longer match what
     * is drawn in the column. */
    const ImGuiStyle &sty = ImGui::GetStyle();
    const float iconH = ImGui::GetTextLineHeight();
    const ImVec2 tileSz = atlasIconSizeFor(TILE_SIZE_X, TILE_SIZE_Y);
    const float lgmW  = atlasIconSizeFor(LGM_WIDTH, LGM_HEIGHT).x;
    /* The header line's height. Text, not sprite: atlasIconSizeFor floors its
     * multiple against the line, so no sprite on this sheet is ever taller
     * than the line and the text always sets it. Kept as a name rather than
     * spelled iconH at the use site so the header reads as "one line tall"
     * and not as an unexplained reuse of the icon height. */
    const float headerH = iconH;
    /* The builder-deaths header sets the whole block's column width, so the
     * gap inside its pair is held here rather than taken from ItemInnerSpacing
     * — a full inner spacing between the man and his skull would widen all six
     * columns to buy nothing. Quarter of a text line keeps the two touching
     * without merging them. */
    const float kSkullBadgeGap = ImTrunc(iconH * 0.25f);
    /* The builder-deaths pair sits this far right of where centring alone
     * puts it. Centring measures the pair as one block, man plus gap plus
     * skull, so its midpoint falls in the gap between them rather than on
     * either sprite — which reads as the pair leaning left of the column.
     * Nudging the block right puts the man nearer the middle and lets the
     * small skull overhang, which is what a badge should do.
     *
     * A fraction of the line, not a flat pixel count. It was 4 px flat, which
     * is a correction sized for one UI scale only: everything it corrects —
     * the man, the badge, the gap between them — grows with the scale, so at
     * 1.5 and 2.0 a flat 4 left the mark drifting further and further left of
     * the number under it. Two ninths of a line is that same 4 px at scale
     * 1.0 and stays right at every other. */
    const float kBuilderDeathsNudgeX = ImTrunc(iconH * (2.0f / 9.0f));
    const float statIconW[6] = {
        /* tank, then the skull — a map tile and an SVG, so two widths. */
        tileSz.x, iconH, tileSz.x, tileSz.x, lgmW,
        /* LGM deaths heads with the man and a small skull after him. */
        lgmW + kSkullBadgeGap + iconH * PLAYERS_SKULL_BADGE_SCALE,
    };
    /* One width for all six, not a width each. The columns used to be sized
     * one by one, which left the builder-deaths column — the only one with two
     * sprites over it — half again as wide as its neighbours and reading as
     * two columns. Every column now takes the widest column's width, so the
     * block is a grid and the numbers in it line up down and across.
     *
     * The widest is normally builder deaths, which is what sets the common
     * width; the max below is still over everything, because a counter that
     * reaches three figures has to have room whichever column it lands in. */
    float statColW = 0.0f;
    for (int c = 0; c < 6; c++) {
        unsigned widest = 0;
        for (int r = 0; r < panelRowCount; r++) {
            if (panelRowBlank[r]) continue;
            unsigned v = slotStatValue(panelRows[r], c);
            if (v > widest) widest = v;
        }
        char buf[16];
        SDL_snprintf(buf, sizeof(buf), "%u", widest);
        float w = ImGui::CalcTextSize(buf).x;
        if (statIconW[c] > w) w = statIconW[c];
        if (w > statColW) statColW = w;
    }
    /* One pixel of slop on top of the padding: a sprite sized to exactly
     * fill the column would otherwise be at the mercy of rounding at the
     * edge. */
    statColW += sty.CellPadding.x * 2.0f + 1.0f;
    float statW[6], statOffX[6];
    float statTotal = 0.0f;
    for (int c = 0; c < 6; c++) {
        statW[c] = statColW;
        statOffX[c] = statTotal;
        statTotal += statColW;
    }

    /* Widest ping the panel will print. The ping itself stays right-aligned
     * on its own width, but the columns to its left have to start at the
     * same x on every row, so they are laid out against this instead. */
    float pingColW = 0.0f;
    for (int r = 0; r < panelRowCount; r++) {
        if (panelRowBlank[r]) continue;
        int slot = panelRows[r];
        char buf[16];
        if (s_playerPing[slot] > 0)
            SDL_snprintf(buf, sizeof(buf), "%dms", (int)s_playerPing[slot]);
        else
            SDL_snprintf(buf, sizeof(buf), "---");
        float w = ImGui::CalcTextSize(buf).x;
        if (w > pingColW) pingColW = w;
    }

    /* ── The list's colours ───────────────────────────────────────────
     * Taken from the same tokens the lobby's player table uses, so the two
     * player lists in the game are one table drawn twice rather than two
     * tables that happen to both have rows. Previously this panel had its
     * own recipe — a black well with a white overlay stripe — reached by a
     * different route to a similar look, which is two things to keep in
     * step and two places to change.
     *
     * Zebra: ImGuiCol_TableRowBg and TableRowBgAlt, exactly as
     * lobby_players.cpp reads them. The theme sets neither, so they are
     * ImGui's own: the first fully transparent, the second white at six
     * percent. One row painted, one bare.
     *
     * Your own row: ImGuiCol_TableRowBg1's part in the lobby is played by
     * black at 64, painted OVER the stripe rather than in place of it, the
     * way the lobby's TableSetBgColor(RowBg1, ...) layers on RowBg0.
     *
     * Header: ImGuiCol_Header behind the counter marks — the theme's blue
     * accent at 70 percent, standing in for the lobby's team-coloured header
     * strip. A lobby panel heads its table with the team's own colour at low
     * alpha; this panel has no team, so it takes the palette's accent and
     * heads the table the same way. Not ImGuiCol_TableHeaderBg: the theme
     * leaves that at ImGui's grey, which reads as another row rather than as
     * the top of the table.
     *
     * Border: ImGuiCol_Border, which the theme DOES set, drawn round the
     * list the way ImGuiChildFlags_Borders draws round each lobby team
     * panel. */
    const ImU32 kRowStripe = ImGui::GetColorU32(ImGuiCol_TableRowBgAlt);
    const ImU32 kSelfRowBg = IM_COL32(0, 0, 0, 64);
    const ImU32 kHeaderBg  = ImGui::GetColorU32(ImGuiCol_Header);
    const ImU32 kListBorder = ImGui::GetColorU32(ImGuiCol_Border);
    /* The line between one row and the next, which is what gives a lobby row
     * its outline: ImGuiTableFlags_BordersInnerH draws one under every row,
     * so a painted row ends up with a line above it and below it and reads
     * as enclosed. This list is not a table and gets none for free, so the
     * same line is drawn by hand in the same colour ImGui would use. */
    const ImU32 kRowDivider = ImGui::GetColorU32(ImGuiCol_TableBorderLight);

    /* How far the rows are held off the list background's edges, and how
     * far that background bleeds out past the window's content box. Taken
     * from the window padding so it follows the UI scale: ScaleAllSizes
     * scales WindowPadding, and nothing here is a raw pixel count. */
    const float listPad = sty.WindowPadding.x * 0.5f;

    /* SameLine() offsets are measured from the window's left edge, while
     * GetContentRegionAvail() inside the row is measured from the cursor —
     * which by then has moved past the alliance mark and the flag, by a
     * different amount on every row. Read one window-relative right edge
     * here, at the start of a line, so the columns and the ping land on the
     * same x in every row. Less the list's right inset: the rows are pushed
     * in from the left with an Indent below, and this is the other half of
     * that, so the block of rows sits centred in its background. */
    const float rowRightX =
        ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - listPad;
    const float statRightX = rowRightX - pingColW - sty.ItemSpacing.x;

    /* x at which content of width w sits centred in column c. Both the header
     * marks and the counters under them use this, so a column is one centred
     * stack from its mark down.
     *
     * The counters were right-aligned, on the reasoning that digits line up
     * under each other as a count reaches two and three figures. Centred is
     * the call here: every column is now one width, so the marks and the
     * numbers share a midline, and a block of six centred columns reads as a
     * grid where a mix of centred marks over right-aligned numbers did not.
     *
     * Trunc so a sprite still starts on a whole pixel — the halving here is
     * exactly what would otherwise leave the pixel art half a pixel off the
     * grid that atlasIconSizeFor just put it on. */
    auto statCentreX = [&](int c, float w) -> float {
        return IM_TRUNC(statRightX - statTotal + statOffX[c] +
                        (statW[c] - w) * 0.5f);
    };

    /* An absolute SameLine offset behind the cursor moves the cursor
     * backwards, and the cell is drawn over the one before it. Every column
     * here is placed that way, so a long name, a large font or a narrow
     * panel puts the counters and the ping on top of the name. Push right
     * instead and let the window clip: a column that will not fit is better
     * cut off than printed over its neighbour. */
    auto sameLineNoBack = [&](float x) {
        /* Corrected in screen coordinates after the fact rather than by
         * converting x first: a SameLine offset is measured from the window's
         * left edge plus the current group and column offsets, and neither of
         * those is readable through the public API. Placing the cursor with
         * SameLine and then pushing it forward is right inside the table the
         * tablet list draws into as well as in the plain window the desktop
         * list uses. */
        float after = ImGui::GetItemRectMax().x + sty.ItemSpacing.x;
        ImGui::SameLine(x);
        ImVec2 at = ImGui::GetCursorScreenPos();
        if (at.x < after) ImGui::SetCursorScreenPos(ImVec2(after, at.y));
    };

    /* Widest row drawn this frame, for the panel's minimum width: the x the
     * name starts at, and the width of the name itself. Everything in front
     * of the name is a fixed width, so those two are the whole measurement.
     * Declared out here so renderPlayerRow can add to them. */
    float widestNameX = 0.0f;
    float widestNameW = 0.0f;

    /* ── The rect a row's background is painted in ────────────────────
     * Not the cursor rect. ImGui grows a Selectable past it so a column of
     * them tiles with no click-gap (imgui_widgets.cpp, Selectable): up and
     * left by IM_TRUNC(half the item spacing), down and right by whatever
     * is left of it. That grown rect is what the hover highlight is drawn
     * in, so it is the only rect a stripe can be painted in and still land
     * on the highlight exactly — which is why this is read back off the
     * item rather than worked out from the cursor and a hand-written
     * offset. The offset is not even a constant: it is the truncated half
     * of ItemSpacing, which imgui_theme.h sets to (8, 6) and ScaleAllSizes
     * then scales.
     *
     * Published out of renderPlayerRow the way widestNameX is. */
    ImVec2 rowBandMin(0.0f, 0.0f);
    ImVec2 rowBandMax(0.0f, 0.0f);
    /* Whether the pointer is over that band, worked out here rather than
     * asked of the row Selectable — ImGui will not report an AllowOverlap
     * item hovered while a widget drawn over it holds the hovered id, which
     * is every cell in the row. Tested against the band rect so the highlight
     * covers exactly what the stripe covers. */
    bool rowHovered = false;
    /* Gate on the window so a popup or a drag over the panel cannot light a
     * row underneath it: IsMouseHoveringRect alone does no window-order test,
     * it only compares coordinates. */
    const bool panelHovered =
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);

    /* The same growth, for the blank rows a departed player leaves behind:
     * they draw a Dummy and have no Selectable to read it off. Kept as one
     * lambda beside the reading above so the two cannot drift apart. */
    auto expandToBandRect = [&](ImVec2 mn, ImVec2 mx) {
        const float spacingL = IM_TRUNC(sty.ItemSpacing.x * 0.5f);
        const float spacingU = IM_TRUNC(sty.ItemSpacing.y * 0.5f);
        rowBandMin = ImVec2(mn.x - spacingL, mn.y - spacingU);
        rowBandMax = ImVec2(mx.x + (sty.ItemSpacing.x - spacingL),
                            mx.y + (sty.ItemSpacing.y - spacingU));
    };

    /* ── One height for every row ─────────────────────────────────────
     * A row is a run of widgets of four different heights, and ImGui lays a
     * run out with their tops on the line rather than their middles. So the
     * row is given one height here — the tallest thing that can appear in
     * one — and every cell is then placed at its own y inside that box.
     *
     * The candidates, each read from the code that draws it:
     *   checkbox                ImGui draws it GetFrameHeight() square
     *   platform / WBN / Steam / brain icons, the mic cell, and the
     *   smart-ping mute cell    sdl3ImguiWbnIconPx() — the ping cell draws an
     *                           ImageButton of exactly the size this panel
     *                           hands renderPlayerPingMuteCell
     *   country flag            sdl3ImguiFlagSize, shorter than a badge
     *   volume slider           GetTextLineHeight() — it is pushed with
     *                           zero FramePadding, so it is a frame with
     *                           its padding taken out, and an empty label
     *                           measures one font size tall
     *   alliance mark, name, counters, ping
     *                           GetTextLineHeight()
     * The flag is never the tallest — it keeps its 11-against-14 proportion
     * against a badge — and a frame with no padding is never taller than one
     * with it, so the max is over the other three. Computed once for the
     * panel rather than per row: nothing in it depends on which player the
     * row is for, and the blank rows the desktop list draws for departed
     * players have to come out the same height. */
    const float panelRowH = ImMax(ImGui::GetFrameHeight(),
                                  ImMax(sdl3ImguiWbnIconPx(),
                                        ImGui::GetTextLineHeight()));

    /* Render a single player row */
    auto renderPlayerRow = [&](int i) {
        const float rowTopY       = ImGui::GetCursorPosY();
        const float rowTopScreenY = ImGui::GetCursorScreenPos().y;
        const float rowStartX     = ImGui::GetCursorPosX();
        /* Less the list's right inset — the Indent around the list holds
         * the left one, and this is the matching one on the right. */
        const float rowWidth      = ImGui::GetContentRegionAvail().x - listPad;
        const float rowH          = panelRowH;
        const float checkW        = ImGui::GetFrameHeight();  /* square */

        /* ImGui nudges text down the line by DC.CurrLineTextBaseOffset, and
         * that stops being zero the moment a framed widget — the checkbox,
         * either icon button, the slider — has been on the line. Every cell
         * in this row places itself, so the offset has nothing left to do
         * and would only drag the later labels off the midline: clear it
         * before each cell. Read through imgui_internal.h, which this file
         * already includes. */
        auto clearTextBase = []() {
            ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = 0.0f;
        };
        /* Put the next widget's top where a widget h tall comes out centred
         * on the row's midline. The same pair of helpers the lobby's player
         * list uses — dialogs/lobby/lobby_players.cpp, cyAbs / cyTextAbs. */
        auto cyAbs = [&](float h) {
            clearTextBase();
            float y = rowTopY + (rowH - h) * 0.5f;
            if (y < rowTopY) y = rowTopY;
            ImGui::SetCursorPosY(y);
        };
        /* Text needs a bias on top of that: ImGui's line box carries empty
         * space above the cap line and an almost-empty descender below it,
         * so centring the box leaves the visible glyphs sitting low. Lift by
         * 12% of the font size, the value the lobby list settled on. */
        auto cyTextAbs = [&]() {
            clearTextBase();
            float h    = ImGui::GetTextLineHeight();
            float bias = ImGui::GetFontSize() * 0.12f;
            float y    = rowTopY + (rowH - h) * 0.5f - bias;
            if (y < rowTopY) y = rowTopY;
            ImGui::SetCursorPosY(y);
        };

        /* ── Full-row hit box ─────────────────────────────────────────
         * One Selectable the size of the whole row, drawn FIRST so every
         * cell below lands on top of it: the row highlights along its full
         * width and height on hover, and a click anywhere in it toggles that
         * player's check state. AllowOverlap is what leaves the widgets
         * drawn over it — the checkbox, the two icon buttons, the volume
         * slider — hoverable and clickable in their own right; coming after
         * it in draw order is the other half of that, so nothing that takes
         * a click may be moved in front of it. NoAutoClosePopups because this
         * panel is also rendered inside a popup, which would close on every
         * click without it.
         *
         * The label is id-only. The name is drawn as text further along the
         * row, where a Selectable spanning the row cannot put it.
         *
         * YOUR OWN ROW gets a plain Dummy instead. There is nothing to select
         * on it — you cannot ally with yourself, and the click was already
         * guarded to do nothing — so a row that lit up under the pointer and
         * then ignored the click was offering something it would not give.
         * The Dummy is the same size, so the row still occupies the same
         * space and still reports a rect for its background. */
        if (i == self) {
            ImGui::Dummy(ImVec2(rowWidth, rowH));
        } else {
            char selectLabel[64];
            snprintf(selectLabel, sizeof(selectLabel), "##psel%d", i);
            /* The Selectable's OWN highlight is pushed transparent and the
             * band is painted by the caller instead — see rowHovered below.
             * ImGui will not light an AllowOverlap item unless it held the
             * hovered id on the previous frame (ItemHoverable), and the cells
             * drawn over this one take that id as the pointer crosses them.
             * Left to ImGui the row therefore lights over the name and the
             * gaps, goes dark over the checkbox, the ping pin and the volume
             * slider, and lights again after — a row that flickers as you
             * track along it. The Selectable stays for the click, the focus
             * stop and the selected state. Only its HOVER painting is taken
             * over: a CHECKED row is still filled by ImGui with
             * ImGuiCol_Header, on the content channel above the band, so a
             * ticked row shows that fill rather than the hover tint. */
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive,  ImVec4(0, 0, 0, 0));
            if (ImGui::Selectable(selectLabel, s_playerChecked[i],
                                  ImGuiSelectableFlags_AllowOverlap |
                                  ImGuiSelectableFlags_NoAutoClosePopups,
                                  ImVec2(rowWidth, rowH))) {
                clientSimTogglePlayerCheckState(cs, (BYTE)i);
            }
            ImGui::PopStyleColor(2);
            imguiHandOnHover();
        }
        /* The rect ImGui just drew the highlight in, for the caller to paint
         * the row's background in. Read here, before anything else is
         * submitted, because it is the last item's rect.
         *
         * A Selectable's rect is already the band: ImGui grows its bb past
         * the cursor rect by half the item spacing before it draws. A Dummy
         * gets no such growth, so the own row — and the blank rows, which
         * also draw a Dummy — has to be grown by hand with the same numbers,
         * or its black background comes out smaller than the stripes around
         * it and sits a couple of pixels low. */
        if (i == self) {
            expandToBandRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        } else {
            rowBandMin = ImGui::GetItemRectMin();
            rowBandMax = ImGui::GetItemRectMax();
        }
        /* Your own row never lights: there is nothing on it to select. */
        rowHovered = (i != self) && panelHovered &&
                     ImGui::IsMouseHoveringRect(rowBandMin, rowBandMax, false);

        /* Back to the row's left edge, still on the row's own line. SameLine
         * rather than a bare SetCursorPos: it leaves ImGui measuring the
         * line from the Selectable's top, which is what keeps the row
         * exactly rowH tall — and so the zebra bands below exactly one row
         * apart — however the cells inside it are placed. */
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::SetCursorPosX(rowStartX);

        /* ── Checkbox, first column ───────────────────────────────────
         * Only another player's row has one — there is nothing to select on
         * your own — so the own row holds the same width with a blank, the
         * way the ping-mute, mic and volume cells already do. Without it
         * every cell on that one row would sit at a different x. */
        cyAbs(checkW);
        if (i != self) {
            char checkLabel[64];
            snprintf(checkLabel, sizeof(checkLabel), "##chk%d", i);
            bool checked = s_playerChecked[i];
            if (ImGui::Checkbox(checkLabel, &checked)) {
                clientSimTogglePlayerCheckState(cs, (BYTE)i);
            }
        } else {
            ImGui::Dummy(ImVec2(checkW, checkW));
        }
        ImGui::SameLine();

        /* Alliance indicator */
        if (i != self) {
            if (isAlly[i]) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.9f, 0.0f, 1.0f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.9f, 0.0f, 0.0f, 1.0f));
            }
            cyTextAbs();
            ImGui::TextUnformatted("*");
            ImGui::PopStyleColor();
            ImGui::SameLine();
        }

        /* Flag icon — skipped for bots (no real country; renderPlayerName
         * below shows a brain icon in the platform-icon slot instead). */
        if (!(s_playerFlags[i] & PLAYER_FLAG_BOT) && s_playerCountry[i][0] != '\0') {
            float flagH = 0.0f;
            sdl3ImguiFlagSize(NULL, &flagH);
            cyAbs(flagH);
            if (drawCountryFlagWithTip(s_playerCountry[i])) {
                ImGui::SameLine();
            }
        }

        /* Platform / WBN / Steam icons (brain icon for bots). Every icon in
         * that run is sdl3ImguiWbnIconPx() tall, so one placement covers it:
         * keepIconY holds the y this call starts at across the run's own
         * SameLine calls, which would otherwise drop icons two and three
         * back onto the line's top.
         *
         * A bot's chip is the green one or the red one to match the alliance
         * mark in front of the name, so the row says whose side it is on
         * twice over rather than showing a neutral glyph beside a coloured
         * star. Your own row can hold no bot, so the self case never arises. */
        cyAbs(sdl3ImguiWbnIconPx());
        RenderPlayerNameOpts nameOpts = { isAlly[i], true };
        renderPlayerNameEx(NULL, s_playerFlags[i], s_playerClientType[i], "",
                           false, &nameOpts);

        const char *label = s_playerName[i][0] ? s_playerName[i] : nullptr;
        char defLabel[16];
        if (!label) {
            snprintf(defLabel, sizeof(defLabel), "%d", i + 1);
            label = defLabel;
        }

        /* Build ping string */
        char pingStr[16];
        if (s_playerPing[i] > 0)
            snprintf(pingStr, sizeof(pingStr), "%dms", (int)s_playerPing[i]);
        else
            snprintf(pingStr, sizeof(pingStr), "---");

        float pingWidth = ImGui::CalcTextSize(pingStr).x;
        float spacing = ImGui::GetStyle().ItemSpacing.x;
        /* Width of the smart-ping mute cell. Independent of voice, so sized
         * outside the voice block below; a blank of the same size is drawn
         * on the local row so the name still starts at the same x there. */
        /* One icon square, the size the mic cell beside it takes and the size
         * the lobby already passes this helper. It was GetFrameHeight() while
         * the cell was a lettered button, which is larger; a frame height is
         * the padding plus the font, and this run sits at the font itself. */
        float pingMuteWidth  = sdl3ImguiWbnIconPx();
#if defined(WINBOLO_VOICE)
        /* The mic cell is one icon square. */
        float micWidth = sdl3ImguiWbnIconPx();
        /* Room the per-player volume slider takes. Held on the local
         * player's row too, which draws a blank there, or the name would
         * start at a different x on that one row. Read before the zero
         * FramePadding is pushed below: the width is three full frames
         * whatever the slider's own frame ends up being. */
        float volWidth  = ImGui::GetFrameHeight() * 3.0f;
#endif
        /* Room the counter columns take out of the row, block plus the gap
         * that separates it from the name — reserved the same way the ping
         * is. The ping is reserved at the width of the widest one in the
         * panel, not this row's, so the block starts at a fixed x while the
         * ping stays hard right on its own width. */
        float statBlock   = showStats ? statTotal + spacing : 0.0f;
        float pingReserve = showStats ? pingColW : pingWidth;

        /* Smart-ping mute toggle, beside the voice cell. Independent of voice,
         * so drawn for every build; a blank on the local player's own row. */
        cyAbs(pingMuteWidth);
        renderPlayerPingMuteCell(cs, i, i == self, pingMuteWidth);
        ImGui::SameLine();

#if defined(WINBOLO_VOICE)
        /* Voice state, between the platform icons and the name. */
        cyAbs(micWidth);
        renderPlayerMicCell(cs, i, s_playerFlags[i], talkingMap,
                            i == self, micWidth, false);
        ImGui::SameLine();

        /* How loud that player is played here, beside their speaker. Local
         * playback only: nothing is sent, and it lasts until they leave. */
        /* Both branches are one text line tall: the slider's label is empty
         * and its FramePadding is zeroed below, which leaves its frame at
         * exactly one font size, and the blank matches it. */
        cyAbs(ImGui::GetTextLineHeight());
        /* Who has a volume worth setting. Nothing arrives from a bot, from a
         * player with no microphone, or from one who has muted their own, so
         * a slider on those rows is a control that can change nothing. They
         * hold the width with a blank instead — the cell still has to be
         * there, or the name and every column after it shift on those rows.
         *
         * Note what this hides in a RUNNING game and not in the lobby: the
         * server strips the microphone bits for players this client is not
         * allied with (server_sim_snapshot.c), mirroring where voice is
         * actually routed, so an enemy reads as having no microphone and
         * their slider goes with it. That matches the mic cell beside it,
         * which already draws nothing for those players for that reason. */
        const bool volHasMic  = (s_playerFlags[i] & PLAYER_FLAG_HAS_MIC) != 0;
        const bool volSelfMut = (s_playerFlags[i] & PLAYER_FLAG_VOICE_MUTED) != 0;
        const bool volIsBot   = (s_playerFlags[i] & PLAYER_FLAG_BOT) != 0;
        if (i == self || volIsBot || !volHasMic || volSelfMut) {
            /* Nothing to set here, but the width is held all the same so
             * every name starts at the same x. */
            ImGui::Dummy(ImVec2(volWidth, ImGui::GetTextLineHeight()));
        } else {
            char volLabel[64];
            snprintf(volLabel, sizeof(volLabel), "##vol%d", i);
            float gain = voiceGetPlayerVolume(i);
            /* A bot sends no audio, so there is no volume to set on it. The
             * slider is still drawn, at the width every other row's takes,
             * but greyed and not draggable.
             *
             * DisabledAlpha is pinned to 1.0 for it, and the grab is greyed
             * by hand instead. BeginDisabled otherwise multiplies the global
             * alpha by DisabledAlpha, which is 0.60, and that dims the
             * slider's FRAME as well as its grab. The theme's FrameBg is
             * opaque, so a dimmed frame turns translucent and takes the
             * colour of the row behind it — which means the same disabled
             * slider is one grey on a striped row and another on a bare one.
             * With every row a bot, as an all-bot game is, that reads as the
             * zebra leaking into the controls. The frame is a control's
             * outline and should not move with the row it sits on; the grab
             * is what has to say the control is dead. */
            bool botRow = (s_playerFlags[i] & PLAYER_FLAG_BOT) != 0;
            if (botRow) {
                ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
                ImGui::BeginDisabled();
                ImGui::PushStyleColor(ImGuiCol_SliderGrab,
                                      ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,
                                      ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            }
            ImGui::SetNextItemWidth(volWidth);
            /* Zero FramePadding for the reason the mic button has it: the
             * default padding would make this taller than the Selectable
             * beside it and leave a dead strip down the row. No value
             * printed in it either — at this width it would be unreadable,
             * and the grab says where the volume is. */
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
            if (ImGui::SliderFloat(volLabel, &gain, 0.0f,
                                   VOICE_PLAYER_VOLUME_MAX, "")) {
                voiceSetPlayerVolume(i, gain);
            }
            ImGui::PopStyleVar();
            imguiHelpTooltip(langGetText(STR_PLAYER_TIP_VOICE_VOLUME));
            if (botRow) {
                ImGui::PopStyleColor(2);
                ImGui::EndDisabled();
                ImGui::PopStyleVar();
            }
        }
        ImGui::SameLine();
#endif

        /* Back to the row's top for the name column — cyAbs of the row's own
         * height lands there — so the box the name is drawn in and the blank
         * that holds the column both start from the same y the rest of the
         * row is measured against.
         *
         * What is left for the name is then read from the cursor rather than
         * added up from the widths of the cells in front of it, which is what
         * this used to do: the cursor is at the name, so the checkbox, the
         * alliance mark, the flag, the icons, the voice cells and the volume
         * slider are already out of the reading, each at the width it really
         * drew at. */
        cyAbs(rowH);
        float nameW = ImGui::GetContentRegionAvail().x - listPad - pingReserve -
                      spacing - statBlock;
        /* A name column of zero or less loses the name altogether. Four
         * characters is enough to tell two players apart; the columns after
         * it are pushed right by the clamp rather than drawn over it. */
        float nameMin = ImGui::CalcTextSize("MMMM").x;
        if (nameW < nameMin) nameW = nameMin;

        /* What this row wants, for the panel's minimum width. */
        float nameStartX = ImGui::GetCursorPosX();
        float nameTextW  = ImGui::CalcTextSize(label).x;
        if (nameStartX > widestNameX) widestNameX = nameStartX;
        if (nameTextW  > widestNameW) widestNameW = nameTextW;

        /* Name, drawn as text over the full-row Selectable rather than as
         * its label: that Selectable spans the row, so a label on it would
         * sit at the row's left edge instead of in the name column.
         * RenderTextClipped is what the Selectable used to do with it — cut
         * at the column's right edge rather than printed over the counters.
         * It draws without adding an item, so the Dummy after it is what
         * holds the column: sameLineNoBack places the counters off
         * GetItemRectMax(), which has to be the column and not the name. */
        const ImVec2 nameCell = ImGui::GetCursorScreenPos();
        const float  nameTextY = rowTopScreenY +
                                 (rowH - ImGui::GetTextLineHeight()) * 0.5f -
                                 ImGui::GetFontSize() * 0.12f;
        /* A seat that is in the roster with nobody on the field — a seat held
         * between waves — is drawn at the lobby's own 45%, for the reason the
         * lobby gives: so a player can tell the seats being held from the bots
         * playing this round. The name only, as there. The counters beside it
         * are this seat's score for the round and stay true while it is off
         * the field, and the cells after them — the ping pin, the mic, the
         * volume — are already dead on a bot row, which every held seat is.
         *
         * RenderTextClipped takes its colour through GetColorU32, so the
         * pushed alpha reaches it. */
        const bool rowUnfielded = clientSimSlotIsUnfielded(cs, (BYTE)i);
        if (rowUnfielded) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                                ImGui::GetStyle().Alpha * 0.45f);
        }
        ImGui::RenderTextClipped(ImVec2(nameCell.x, nameTextY),
                                 ImVec2(nameCell.x + nameW,
                                        rowTopScreenY + rowH),
                                 label, NULL, NULL, ImVec2(0.0f, 0.0f));
        if (rowUnfielded) {
            ImGui::PopStyleVar();
        }
        ImGui::Dummy(ImVec2(nameW, 1.0f));

        /* Live counters, centred in their columns under the marks that name
         * them, so each column reads as one stack. */
        if (showStats) {
            for (int c = 0; c < 6; c++) {
                char numBuf[16];
                SDL_snprintf(numBuf, sizeof(numBuf), "%u", slotStatValue(i, c));
                sameLineNoBack(statCentreX(c, ImGui::CalcTextSize(numBuf).x));
                cyTextAbs();
                ImGui::TextUnformatted(numBuf);
            }
        }

        /* Right-aligned ping. The single-column path measures from the
         * window-relative right edge so the ping does not shift row to row
         * with the width of the icons in front of the name — the counter
         * columns beside it would shift with it. The two-column tablet path
         * draws inside a table cell, where a SameLine offset is measured
         * from the cell and not from the window, so it uses the row's own
         * width: the same distance, counted from the cell's left edge. */
        sameLineNoBack((showStats ? rowRightX : rowWidth) - pingWidth);
        cyTextAbs();
        ImVec4 pingColor = imguiPingBandColor(
            cs ? clientSimGetPlayerPingBand(cs, (BYTE)i)
               : pingBandClassify(s_playerPing[i]));
        ImGui::PushStyleColor(ImGuiCol_Text, pingColor);
        ImGui::TextUnformatted(pingStr);
        ImGui::PopStyleColor();
    };

    /* ── Open the list ────────────────────────────────────────────────
     * Everything from here to the matching close is one block on one
     * background: the counter-column header as well as the rows, so the
     * two read as a single table rather than a header floating over a
     * shaded list.
     *
     * Three draw channels, merged in order, because the background's
     * height is only known once the rows have been drawn and it still has
     * to come out underneath them: 0 the list background, 1 the per-row
     * bands, 2 everything the rows themselves submit. The Selectable's own
     * hover and selected highlight goes to channel 2 with the rest of the
     * row, so it lands over a band and over the black own-row background
     * rather than under them.
     *
     * The x span is read here, at the start of a line and before the
     * Indent, so it is the window's whole content width plus the bleed. */
    const float listX0   = ImGui::GetCursorScreenPos().x - listPad;
    const float listX1   = listX0 + ImGui::GetContentRegionAvail().x +
                           listPad * 2.0f;
    const float listTopY = ImGui::GetCursorScreenPos().y;
    ImDrawList        *listDL = ImGui::GetWindowDrawList();
    ImDrawListSplitter listSplit;
    listSplit.Split(listDL, 3);
    listSplit.SetCurrentChannel(listDL, 2);

    /* The rows' left inset; rowRightX above already carries the right one.
     * A Dummy for the top inset — measured, not bled, so the first band can
     * never reach the background's rounded corner. */
    ImGui::Indent(listPad);
    ImGui::Dummy(ImVec2(1.0f, listPad));

    /* Header line for the counter columns: the map's own art for what each
     * one counts, drawn at the same x offsets the rows use so every sprite
     * sits over its column, with the written column name on the tooltip.
     * The name region is left empty. */
    if (showStats && panelRowCount > 0) {
        /* The sheet this window can draw from: the game's own, or the
         * pop-out's copy of it. With neither there is no map art to mark the
         * columns with, and the draw below would silently do nothing — it
         * cannot report a texture it never had — so the whole line prints its
         * written names instead, all six of them, rather than mixing sprites
         * and words. */
        SDL_Texture *headerTiles = activeTilesTexture();
        const bool headerAsText = (headerTiles == nullptr);
        /* Opens the header line. Its height is the text's: atlasIconSizeFor
         * floors each sprite's multiple against the line, so no mark on this
         * sheet is ever taller than the line it sits on. */
        const float headerTopY = ImGui::GetCursorScreenPos().y;
        ImGui::Dummy(ImVec2(1.0f, headerH));
        /* The header's own background, standing in for the team-coloured
         * strip a lobby team panel puts behind its header row — this panel
         * has no team to colour it with, so it takes the table header colour
         * instead. Painted on the background channel, the full width of the
         * list, so the marks sit on it rather than beside it. */
        listSplit.SetCurrentChannel(listDL, 0);
        listDL->AddRectFilled(
            ImVec2(listX0, headerTopY - sty.ItemSpacing.y * 0.5f),
            ImVec2(listX1, ImGui::GetCursorScreenPos().y - sty.ItemSpacing.y * 0.5f),
            kHeaderBg);
        listSplit.SetCurrentChannel(listDL, 2);
        for (int c = 0; c < 6; c++) {
            const char *label = langGetText(statColStr[c]);
            float headX = statCentreX(c, statIconW[c]);
            /* Builder deaths only — the one header that is two sprites, and
             * the one whose centre lands between them. Shifting the start
             * moves the man and his skull together. */
            if (c == 5) headX += kBuilderDeathsNudgeX;
            sameLineNoBack(headX);
            if (headerAsText) {
                ImGui::TextUnformatted(label);
                imguiHelpTooltip(label);
                continue;
            }
            bool drewIcon = true;
            switch (c) {
                case 0:
                    drawAtlasIconFrom(headerTiles, TANK_SELF_0_X, TANK_SELF_0_Y,
                                      TILE_SIZE_X, TILE_SIZE_Y);
                    break;
                case 1:
                    drewIcon = playersPanelDrawSkull();
                    break;
                case 2:
                    drawAtlasIconFrom(headerTiles, BASE_GOOD_X, BASE_GOOD_Y,
                                      TILE_SIZE_X, TILE_SIZE_Y);
                    break;
                case 3:
                    drawAtlasIconFrom(headerTiles, PILL_EVIL15_X, PILL_EVIL15_Y,
                                      TILE_SIZE_X, TILE_SIZE_Y);
                    break;
                case 4:
                    drawAtlasIconFrom(headerTiles, LGM0_X, LGM0_Y,
                                      LGM_WIDTH, LGM_HEIGHT);
                    break;
                default:
                    /* Man then skull — the pair reads as "little men lost",
                     * against the previous column's bare man for the ones
                     * you killed. Without the skull the pair is ambiguous,
                     * so that case falls back to the written label.
                     *
                     * The skull is drawn small and tight against the man,
                     * not at his height with a full gap. Two full-height
                     * sprites made this column half again as wide as any
                     * other, and a wide column with two marks over it and
                     * one number under it reads as two columns, the left one
                     * empty. Small, it marks the man instead. */
                    drawAtlasIconFrom(headerTiles, LGM0_X, LGM0_Y,
                                      LGM_WIDTH, LGM_HEIGHT);
                    imguiHelpTooltip(label);
                    ImGui::SameLine(0.0f, kSkullBadgeGap);
                    drewIcon = playersPanelDrawSkull(PLAYERS_SKULL_BADGE_SCALE);
                    break;
            }
            /* No sprite means no column marker at all, so the written name
             * stands in for it even though it is wider than the column. */
            if (drewIcon) imguiHelpTooltip(label);
            else          ImGui::TextUnformatted(label);
        }
    }

    /* Player list — 2 columns on tablet, single column on desktop */
    if (uiModeIsTablet() && enabledCount > 1) {
        int half = (enabledCount + 1) / 2;
        if (ImGui::BeginTable("##playerCols", 2, ImGuiTableFlags_None)) {
            ImGui::TableNextColumn();
            for (int idx = 0; idx < half; idx++)
                renderPlayerRow(enabledPlayers[idx]);
            ImGui::TableNextColumn();
            for (int idx = half; idx < enabledCount; idx++)
                renderPlayerRow(enabledPlayers[idx]);
            ImGui::EndTable();
        }
    } else {
        /* Zebra rows, and the local player's own row in flat black. This
         * list is not a table — a row is a run of widgets on one line — so
         * there is no RowBg to set and a row's background is painted by
         * hand, on the splitter's band channel so it comes out under the
         * row's widgets and under the Selectable's own highlight.
         *
         * Painted in the rect renderPlayerRow read back off that
         * Selectable, never one worked out from the cursor: that rect IS
         * the hover highlight, so a band drawn in it agrees with the
         * highlight on all four edges by construction. The two differ —
         * ImGui grows a Selectable by half the item spacing on every side —
         * and a cursor-derived band sat a couple of pixels low and a couple
         * of pixels wide against it.
         *
         * Consecutive rows tile with no gap: a row's rect ends at
         *   rowTop + rowH + (ItemSpacing.y - trunc(ItemSpacing.y/2))
         * and the next row's begins at
         *   trunc(rowTop + rowH + ItemSpacing.y) - trunc(ItemSpacing.y/2),
         * the same number whenever the row pitch is whole, whatever the
         * spacing and whether it is odd or even. Where the pitch is not
         * whole — a fractional row height at some UI scales — ImGui's own
         * truncation of the cursor leaves the next rect starting up to a
         * pixel EARLY, so rows overlap rather than part. That is ImGui's
         * behaviour for a column of Selectables and not something to correct
         * here: correcting it would move the band off the highlight, which
         * is the one thing it has to sit on. Two stripes are never adjacent
         * anyway — they alternate — so it can only show where the black own
         * row meets a stripe, and there the opaque black wins the pixel. */
        for (int r = 0; r < panelRowCount; r++) {
            if (panelRowBlank[r]) {
                /* Slot whose player left mid-round: an empty line the height
                 * of a row, so the lines below it stay where they were — the
                 * row's own height, or its band would come out shorter than
                 * the bands around it. Given the row's full width as well,
                 * so growing its item rect below lands on the same four
                 * edges a real row's Selectable does. */
                ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x - listPad,
                                    panelRowH));
                expandToBandRect(ImGui::GetItemRectMin(),
                                 ImGui::GetItemRectMax());
                rowHovered = false;   /* nobody there to point at */
            } else {
                renderPlayerRow(panelRows[r]);
            }
            /* Blank rows are striped with the rest, and so is the own row:
             * passing over either would shift the pattern for every row
             * below it.
             *
             * The own row's black goes ON TOP of whatever stripe that row
             * already has, not instead of it, which is how the lobby layers
             * its own — TableSetBgColor(RowBg1) over RowBg0. So your row is
             * darker than a bare row and darker again than a striped one,
             * and the zebra still runs through it. */
            const ImU32 rowBg   = (r & 1) ? kRowStripe : 0;
            const bool  rowSelf = !panelRowBlank[r] && panelRows[r] == (int)self;
            if (rowBg != 0 || rowSelf || rowHovered) {
                listSplit.SetCurrentChannel(listDL, 1);
                if (rowBg != 0) {
                    listDL->AddRectFilled(rowBandMin, rowBandMax, rowBg);
                }
                if (rowSelf) {
                    listDL->AddRectFilled(rowBandMin, rowBandMax, kSelfRowBg);
                }
                /* The hover highlight, over the row's own background rather
                 * than instead of it, and drawn here rather than left to the
                 * Selectable — see the row's own note. Same rect as the
                 * stripe, so the two coincide on all four edges, and the
                 * theme's own colour so it matches every other hover in the
                 * game. */
                if (rowHovered) {
                    listDL->AddRectFilled(rowBandMin, rowBandMax,
                                          ImGui::GetColorU32(ImGuiCol_HeaderHovered));
                }
                listSplit.SetCurrentChannel(listDL, 2);
            }
            /* The divider under the row, drawn for every row and not only a
             * painted one: a line under the painted rows alone would draw a
             * box round each of those and leave the bare ones open, where
             * BordersInnerH gives a lobby row a line above AND below by
             * putting one under all of them. The last row's line is the one
             * the list's own border already draws, so it is skipped. */
            if (r + 1 < panelRowCount) {
                listSplit.SetCurrentChannel(listDL, 1);
                listDL->AddLine(ImVec2(rowBandMin.x, rowBandMax.y - 1.0f),
                                ImVec2(rowBandMax.x, rowBandMax.y - 1.0f),
                                kRowDivider, 1.0f, ImDrawFlags_StrokeLegacy);
                listSplit.SetCurrentChannel(listDL, 2);
            }
        }
    }

    /* ── Close the list ───────────────────────────────────────────────
     * The bottom inset, then the background under everything since the
     * Indent. Measured from the cursor, which is in screen space and has
     * scrolled with the rows, so a scrolled list keeps its background. */
    ImGui::Dummy(ImVec2(1.0f, listPad));
    const float listBotY = ImGui::GetCursorScreenPos().y - sty.ItemSpacing.y;
    ImGui::Unindent(listPad);

    listSplit.SetCurrentChannel(listDL, 0);
    /* A border round the list and no fill behind it, which is what a lobby
     * team panel is: BeginChild with ImGuiChildFlags_Borders over a ChildBg
     * the theme leaves at alpha zero. Drawn here rather than by an actual
     * child window because a child re-bases every coordinate inside it, and
     * the column arithmetic in this function — rowRightX, statRightX,
     * sameLineNoBack, widestNameX — is all measured against the window.
     *
     * Nothing in the list, nothing to draw round: a panel with no rows would
     * otherwise show an empty box. */
    if (panelRowCount > 0) {
        listDL->AddRect(ImVec2(listX0, listTopY),
                        ImVec2(listX1, listBotY),
                        kListBorder, sty.FrameRounding, 0,
                        sty.ChildBorderSize > 0.0f ? sty.ChildBorderSize : 1.0f);
    }
    listSplit.Merge(listDL);

    /* What one row actually needs, measured rather than guessed: everything
     * in front of the name is a fixed width, so the widest name start plus
     * the widest name, the counter block, the ping and the window's own
     * padding is the width below which the row starts colliding.
     * renderPlayersPanel reads it on the next frame. Not published while
     * drawing into a pop-out, whose width has nothing to say about the
     * docked panel's. */
    if (!s_popOutRenderer) {
        /* The left padding is already inside the recorded cursor x, and so is
         * the list's left inset — GetCursorPosX carries the Indent — so only
         * the right ones are added here, the list's inset and the window's
         * padding, plus the scrollbar so a list long enough to scroll does
         * not lose a column to the bar. */
        s_playersPanelNeedW = widestNameX + widestNameW + sty.ItemSpacing.x +
                              (showStats ? statTotal + sty.ItemSpacing.x : 0.0f) +
                              pingColW + listPad + sty.WindowPadding.x +
                              sty.ScrollbarSize;
    }

    /* Alliance actions. BOTH buttons are always drawn, and the one that does
     * not apply right now is disabled rather than taken away — the same way
     * the WinBolo menu lists the pair. This used to show one or the other,
     * which left the panel with a single button whose meaning changed under
     * you, and nothing to tell you the other action existed at all. A control
     * that greys out is easier to find than one that is not there. */
    /* No rule between the list and these: the list draws its own border now,
     * so a separator right under it would be a second line a few pixels
     * below the first. The rules further down, between the alliance buttons
     * and the votes and again before the server toggle, still earn their
     * place — those groups are bare stacks of full-width buttons with
     * nothing else to part them. */
    {
        /* The same rule the Players menu and the WinBolo menu use. */
        AllianceActionState al = allianceActionState(cs);
        bool rankedGame = al.rankedGame;

        if (!al.canRequest) ImGui::BeginDisabled();
        if (ImGui::Button(langGetText(STR_REQUEST_ALLIANCE), ImVec2(-1, 0))) {
            clientSimRequestAllianceSelected(cs);
            sdl3ImguiNoteAllianceRequested();
        }
        imguiHandOnHover();
        if (!al.canRequest) ImGui::EndDisabled();
        if (rankedGame && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", langGetText(STR_ALLIANCE_RANKED_DISABLED));
        }

        /* Leave only means anything while you are in an alliance. */
        if (!al.canLeave) ImGui::BeginDisabled();
        if (ImGui::Button(langGetText(STR_LEAVE_ALLIANCE), ImVec2(-1, 0))) {
            clientSimLeaveAllianceSelf(cs);
        }
        imguiHandOnHover();
        if (!al.canLeave) ImGui::EndDisabled();

        /* Controller users can't hover for the tooltip — show the reason
           as a greyed caption under the disabled button. */
        if (rankedGame && uiShouldUseControllerMode()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", langGetText(STR_ALLIANCE_RANKED_DISABLED));
            ImGui::PopStyleColor();
        }
    }

    /* Inbound alliance request — accept/decline here so it's reachable
       with a controller (the overlay is NoNavInputs). */
    {
        const char *reqName = NULL;
        BYTE reqNum = 0;
        if (alliancePendingGet(&reqName, &reqNum)) {
            ImGui::Separator();
            MessageArgs args = {};
            strncpy(args.playerName, reqName, sizeof(args.playerName) - 1);
            args.playerFlags = clientSimGetPlayerAccountFlags(cs, reqNum);
            clientSimGetPlayerCountryCode(cs, reqNum, args.playerCountry);
            ImGui::TextWrapped("%s", langGetTextFmt(STR_DLGALLIANCE_BLURB, &args));
            if (ImGui::Button(langGetText(STR_DLGALLIANCE_ACCEPT))) {
                clientSimAllianceAccept(cs, reqNum);
                allianceClearPending();
            }
            imguiHandOnHover();
            ImGui::SameLine();
            if (ImGui::Button(langGetText(STR_DLGALLIANCE_DECLINE))) {
                allianceClearPending();
            }
            imguiHandOnHover();
        }
    }

    /* In-game vote actions — siblings of Request Alliance, only during
     * the running game phase and only on lobby-enabled servers (votes
     * return to the lobby; the server rejects them when there is none).
     *
     * Ruled off from the alliance buttons above. They are all full-width
     * buttons in one stack, so without a line the two groups read as one
     * list and "Surrender" sits directly under "Leave Alliance" as though it
     * belonged with it. The rule goes inside this test, not before it, so a
     * game with no votes to offer does not show a line with nothing under
     * it. */
    if (clientSimGetNetStatus(cs) == netRunning && clientSimIsLobbyAvailable(cs)) {
        ImGui::Separator();
        /* Count active teams (distinct teamNumber across connected
         * humans) for the surrender precondition. */
        bool teamSeen[17] = {0};
        int activeTeams = 0;
        for (int i = 0; i < MAX_PLAYERS; i++) {
            const ClientLobbySlot *ls = clientSimGetLobbySlot(cs, (BYTE)i);
            if (!ls || !ls->connected || ls->isBot) continue;
            uint8_t t = ls->teamNumber;
            if (t == 0 || t > 16) continue;
            if (!teamSeen[t]) { teamSeen[t] = true; activeTeams++; }
        }

        if (ImGui::Button(langGetText(STR_VOTE_BACK_TO_LOBBY), ImVec2(-1, 0))) {
            clientSimNetSendGameVoteToggle(cs, GAME_VOTE_KIND_BACK_TO_LOBBY,
                                           GAME_VOTE_TOGGLE_OPEN_ONLY);
            clientSimSetGameVoteWidgetVisible(cs, GAME_VOTE_KIND_BACK_TO_LOBBY, true);
        }

        const ClientLobbySlot *meSlot =
            clientSimGetLobbySlot(cs, clientSimGetMyPlayerNum(cs));
        bool meUnassigned = (meSlot && meSlot->teamNumber == 0);
        bool surrDisabled = (activeTeams != 2) || meUnassigned;
        if (surrDisabled) ImGui::BeginDisabled();
        if (ImGui::Button(langGetText(STR_VOTE_SURRENDER), ImVec2(-1, 0))) {
            clientSimNetSendGameVoteToggle(cs, GAME_VOTE_KIND_SURRENDER,
                                           GAME_VOTE_TOGGLE_OPEN_ONLY);
            clientSimSetGameVoteWidgetVisible(cs, GAME_VOTE_KIND_SURRENDER, true);
        }
        if (surrDisabled) ImGui::EndDisabled();
        if (surrDisabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (meUnassigned) {
                ImGui::SetTooltip("%s", langGetText(STR_VOTE_SURRENDER_PICK_TEAM_TIP));
            } else {
                ImGui::SetTooltip("%s", langGetText(STR_VOTE_SURRENDER_TWO_TEAMS_TIP));
            }
        }
        /* Controller users can't hover for the tooltip — show the reason
           as a greyed caption under the disabled button. */
        if (surrDisabled && uiShouldUseControllerMode()) {
            const char *reason = meUnassigned
                ? langGetText(STR_VOTE_SURRENDER_PICK_TEAM_TIP)
                : langGetText(STR_VOTE_SURRENDER_TWO_TEAMS_TIP);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", reason);
            ImGui::PopStyleColor();
        }

        /* Answer rows for any in-flight vote — reachable with a
           controller (the overlay is NoNavInputs). */
        static const uint8_t voteAnswerKinds[] = {
            GAME_VOTE_KIND_BACK_TO_LOBBY, GAME_VOTE_KIND_SURRENDER
        };
        for (size_t vk = 0; vk < sizeof(voteAnswerKinds)/sizeof(voteAnswerKinds[0]); vk++) {
            uint8_t vkind = voteAnswerKinds[vk];
            ClientGameVoteSnapshot vs = {};
            if (!clientSimGetGameVote(cs, vkind, &vs)) continue;
            if (vs.active != GAME_VOTE_ACTIVE_RUNNING) continue;
            /* Surrender votes are private to the surrendering team — non-members
             * don't see the row at all (back-to-lobby stays visible to all). */
            if (!localCanAnswerGameVote(cs, &vs)) continue;
            ImGui::Separator();
            const char *vnm = (vkind == GAME_VOTE_KIND_BACK_TO_LOBBY)
                              ? langGetText(STR_VOTE_BACK_TO_LOBBY)
                              : langGetText(STR_VOTE_SURRENDER);
            ImGui::Text("%s: %u / %u", vnm,
                        (unsigned)vs.yesCount, (unsigned)vs.threshold);
            BYTE vme = clientSimGetMyPlayerNum(cs);
            bool vMyYes = (vme < 16) && ((vs.votes >> vme) & 1u);
            char yLbl[40]; snprintf(yLbl, sizeof(yLbl), "%s##vy%u", langGetText(STR_YES), (unsigned)vkind);
            char nLbl[40]; snprintf(nLbl, sizeof(nLbl), "%s##vn%u", langGetText(STR_NO),  (unsigned)vkind);
            if (vMyYes) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.6f, 0.0f, 1.0f));
            if (ImGui::Button(yLbl, ImVec2(dialogFontW(80.0f), 0)))
                clientSimNetSendGameVoteToggle(cs, vkind, GAME_VOTE_TOGGLE_YES);
            if (vMyYes) ImGui::PopStyleColor();
            imguiHandOnHover();
            ImGui::SameLine();
            if (ImGui::Button(nLbl, ImVec2(dialogFontW(80.0f), 0)))
                clientSimNetSendGameVoteToggle(cs, vkind, GAME_VOTE_TOGGLE_NO);
            imguiHandOnHover();
        }
    }

    /* Allow new players toggle. Ruled off from the votes above: it is a
     * server setting that stands on its own, not another action in that
     * stack, and it is the last thing in the panel. Unconditional, unlike
     * the rule before the votes — this toggle always draws, so the line
     * always has something under it. */
    ImGui::Separator();
    {
        bool anp = (bool)allowNewPlayers;
        if (ImGui::Checkbox(langGetText(STR_ALLOW_NEW_PLAYERS), &anp))
            windowMenuAllowNewPlayers_toggle(cs);
    }
}

static void renderPlayersPanel(ClientSim *cs) {
    if (!s_showPlayersPanel || s_popPlayers.open) return;

    if (uiModeIsTablet()) {
        ImGuiIO &io = ImGui::GetIO();
        float w = io.DisplaySize.x * 0.8f;
        float h = io.DisplaySize.y * 0.8f;
        ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    } else {
        /* Cap the panel to the viewport work area so a large font (or a
         * small game window) can't push it taller than the screen and clip
         * the bottom off-screen; ImGui then shows a scrollbar for overflow.
         * The default size is also clamped so it never opens oversized. */
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        float maxW = vp->WorkSize.x, maxH = vp->WorkSize.y;
        /* Every cell in a row except the name is reserved at a fixed width -
         * alliance mark, flags, icons, checkbox, voice cell, volume slider,
         * six counter columns and the ping - so 760 is what leaves the name
         * room rather than a few squeezed characters. Opening at 90% of the
         * work area instead of all of it keeps some of the map in view when
         * the game window is small. */
        ImGui::SetNextWindowSize(ImVec2(SDL_min(760 * s_uiScale, maxW * 0.9f),
                                        SDL_min(560 * s_uiScale, maxH * 0.9f)),
                                 ImGuiCond_FirstUseEver);
        /* Floor the width at what a row measured last frame, so the panel
         * cannot be dragged down to where the columns start running into the
         * name. The measurement is applied here rather than to the size
         * above because ImGuiCond_FirstUseEver applies on the frame the
         * window is created, before any row has been drawn, so a floor under
         * the opening size would never see it; constraints are applied every
         * frame. Capped at the work area so it can never pin the panel wider
         * than the screen. */
        float minW = 420 * s_uiScale;
        if (s_playersPanelNeedW > minW) minW = s_playersPanelNeedW;
        if (minW > maxW) minW = maxW;
        ImGui::SetNextWindowSizeConstraints(ImVec2(minW, 200 * s_uiScale),
                                            ImVec2(maxW, maxH));
    }
    bool *pOpen = uiModeIsTablet() ? nullptr : &s_showPlayersPanel;
    ImGuiWindowFlags flags = uiModeIsTablet() ? (ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse) : 0;
    char title[128];
    snprintf(title, sizeof(title), "%s###playerspanel", langGetText(STR_DLGPLAYERS_TITLE));
    if (!ImGui::Begin(title, pOpen, flags)) {
        ImGui::End();
        return;
    }
    renderPlayersContent(cs);
    ImGui::End();
}

/* -------------------------------------------------------
 * The scenario panel
 *
 * A scenario puts information in front of players by
 * sending a display list, and this is where panel 0 — the
 * in-game square — lands: a small window over the game
 * view, one panel unit to one pixel at zoom 1 and scaled
 * with the game's zoom from there.
 *
 * It is not one of the status panels. Those are a fixed
 * column at the positions src/gui/positions.h names and
 * cannot be dragged. This one is the player's to put where
 * they like, and where they put it is kept in the
 * preferences.
 *
 * Drawn only while panel 0 holds a list with something in
 * it. An empty list is a scenario taking the panel away, so
 * an empty frame left sitting on the map would be showing
 * the player something the scenario had just removed.
 *
 * Panel 0 is the only panel there is, so this is the only
 * place a display list is drawn.
 * ------------------------------------------------------- */

/* How far in from the corner of the game view the panel sits the first time
   it is shown, in panel units so the inset scales with it. The corner is the
   top-left (scnPanelDefaultPlace), or the top-right when the default size
   does not fit at the top-left. */
#define SCN_PANEL_DEFAULT_INSET 4.0f

/* The smallest the panel is ever drawn, in screen pixels. Small enough to
   tuck out of the way in a corner, large enough that the two corner handles
   are still something a pointer can be put on: below this the handles, which
   are a quarter of the side each, stop being separable. */
#define SCN_PANEL_MIN_PX 32.0f

/* How close the resize drag has to come to a cardinal size before the panel
   jumps to it, in screen pixels. Three is about one step of a pointer being
   moved deliberately, so a drag travelling past a cardinal at speed is not
   caught by it and a drag being eased onto one lands on it. */
#define SCN_PANEL_SNAP_PX 3.0f

/* The resize grip at the bottom right, in screen pixels. Never more than a
   quarter of the side, so a panel shrunk to SCN_PANEL_MIN_PX is not simply
   handles with no panel between them. */
#define SCN_PANEL_HANDLE_PX 14.0f

/* The title bar across the top of the panel, in screen pixels. It is where
   the panel is dragged from and it carries the settings button at its right
   end, which is what a title bar on any other window does. Clamped to a
   quarter of the side for the reason the resize grip is, so a panel taken
   down to SCN_PANEL_MIN_PX still has panel under its bar. */
#define SCN_PANEL_BAR_PX 20.0f

/* The two opacities each window has, background and text, are percents
   with the defaults and rules in scn_panel_prefs.h: SCN_BG_OPACITY_DEFAULT
   is 43, which scnBackingAlpha turns into 110 of 255, the backing these
   windows had before there was a setting, and SCN_TEXT_OPACITY_DEFAULT is
   100, the drawing at full strength. The background percent is the
   backing's real alpha, so 100 is opaque black. The Scenario Text window's
   background default is SCN_TEXT_WINDOW_BG_OPACITY_DEFAULT, 0, so its lines
   stand on the map with no backing until the player sets one. */

/* How far off the gear the settings window first appears, in screen pixels.
   Clear of the panel rather than on top of it: the whole point of the window
   is to watch the panel change while the opacity sliders move, and a window
   sitting over the square would hide the thing being adjusted. */
#define SCN_PANEL_DIALOG_GAP 6.0f

/* How wide each opacity slider is drawn, in screen pixels. Set rather than
   left to ImGui, which gives an auto-resizing window's item the whole
   remaining content width: with one short row that comes out as a stubby
   grab that is hard to place a percent with. */
#define SCN_PANEL_DIALOG_SLIDER_W 160.0f

/* The sizes the resize drag snaps to, as percents of the size the game's own
   zoom gives the panel. A hundred is that size exactly, which is the size
   every scenario was laid out against and the one worth being able to get
   back to by feel. The list is SCN_PANEL_CARDINALS in scenario_panel_draw.h,
   where the default size is picked from it. */
static const int scnPanelCardinals[] = SCN_PANEL_CARDINALS;

/* The name a seat is playing under, for the list's name primitive. NULL for
   a seat nobody holds, which is what makes that primitive draw nothing. */
static const char *scnPanelPlayerName(void *ctx, uint8_t slot) {
    const char *name;
    (void)ctx;
    name = sdl3ImguiGetPlayerName((unsigned char)slot);
    if (name == nullptr || name[0] == '\0') return nullptr;
    return name;
}

/* The way the view on screen faces, radians clockwise from north, for the
   panel's rose and needles: 0 for the classic view, which is north-up. */
static float scnPanelViewYaw(void) {
#if defined(WINBOLO_SCENE3D)
    const Scene3dView *scene = sdl3DrawScene3dView();
    if (scene != nullptr) {
        const Scene3dCamera *cam = scene3dViewCamera(scene);
        if (cam != nullptr) return cam->yaw;
    }
#endif
    return 0.0f;
}

/* Fill in what every panel drawn now shares: the names, the clock, the
   view's yaw and where the player's tank is for a needle_to to point from.
   The caller sets scale, alpha and tiles, which depend on where it draws. */
static void scnPanelEnvFill(ClientSim *cs, ScnPanelDrawEnv *env) {
    float mx = 0.0f, my = 0.0f;

    memset(env, 0, sizeof(*env));
    env->playerName = scnPanelPlayerName;
    env->ctx        = nullptr;
    /* The tick a ClientSim last heard from the server — the clock the
       scenario counted its timer's tick on. */
    env->tick       = clientSimGetLastServerTick(cs);
    env->yaw        = scnPanelViewYaw();
    /* The map squares come back with the place inside the square as the
       fraction, so a world unit is a 256th of one. */
    env->haveSelf   = clientSimGetMyTankMapPosF(cs, &mx, &my);
    env->selfX      = mx * (float)SCN_PANEL_WORLD_PER_SQUARE;
    env->selfY      = my * (float)SCN_PANEL_WORLD_PER_SQUARE;
}

/* The list the scenario panel shows, or NULL when there is nothing to show:
   no ClientSim, no list, or a list the scenario cleared. */
static const ScnPanelList *scnPanelShownList(ClientSim *cs) {
    const ScnPanelList *list =
        (cs != nullptr) ? clientSimGetScnPanel(cs, 0) : nullptr;
    if (list == nullptr || list->count == 0) return nullptr;
    return list;
}

bool sdl3ImguiScnPanelShown(struct ClientSim *cs) {
    return scnPanelShownList(cs) != nullptr;
}

void sdl3ImguiScnPanelDraw(struct ClientSim *cs, float originX, float originY,
                           float side, float alpha, bool backing) {
    const ScnPanelList *list = scnPanelShownList(cs);
    if (list == nullptr || side <= 0.0f) return;

    if (backing) {
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(originX, originY), ImVec2(originX + side, originY + side),
            IM_COL32(0, 0, 0,
                     (int)lroundf(alpha * (float)scnBackingAlpha(
                                              SCN_BG_OPACITY_DEFAULT))));
    }

    ScnPanelDrawEnv env;
    scnPanelEnvFill(cs, &env);
    /* The scale the square is really being drawn at, which is the side it
       is on screen over the 128 units a list is written in. The game's zoom
       on its own would leave a resized window's drawing at the size it was. */
    env.scale      = side / (float)SCN_PANEL_UNITS;
    env.alpha      = alpha;
    env.tiles      = (void *)sdl3DrawGetTilesTexture();
    scnPanelDraw(list, originX, originY, &env);
}

#if defined(WINBOLO_SCENE3D)
int sdl3ImguiScnNeedleTargets(struct ClientSim *cs,
                              struct ScnPanelNeedleTarget *out, int max) {
    int n = 0;
    if (cs == nullptr || out == nullptr) return 0;
    for (int owner = 0; owner < SCN_PANEL_OWNERS && n < max; owner++) {
        n += scnPanelNeedleTargets(
            clientSimGetScnPanelOf(cs, 0, (uint8_t)owner), out + n, max - n);
    }
    return n;
}
#endif

/* -------------------------------------------------------
 * One scenario panel per script
 *
 * A round runs one scenario and up to nine mods, and each may draw a panel.
 * The client keeps one list per script (clientSimGetScnPanelOf), and this
 * frontend gives each its own view: an ImGui window in the game, or an OS
 * window of its own when the player pops it out. A view is indexed by the
 * script's position on the round's list, the owner the panel byte carries.
 *
 * Each view is keyed by the script's file name, which is what its rows in
 * the preferences file are kept under: the layout row (position, size,
 * opacity), the shown flag behind Brains > Info Overlay, and the pop-out row.
 * ------------------------------------------------------- */

/* Pop-outs are separate OS windows, which the web, Android and iOS builds
   do not have. The tablet UI on desktop has none either; that is a runtime
   test (scnPanelPopOutAvailable). */
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && \
    !(defined(__APPLE__) && TARGET_OS_IOS)
#define SCN_POPOUT_BUILT 1
#else
#define SCN_POPOUT_BUILT 0
#endif

/* The gear and the X are at least this big, in screen pixels, whatever the
   UI scale: small enough UI scales would otherwise shrink them past what a
   finger can hit. They grow with the UI scale above it, and a panel shrunk
   right down caps them at a share of its side. */
#define SCN_PANEL_BTN_MIN_PX 22.0f

/* How long the gear and the X stay up after the pointer leaves the panel, in
   milliseconds. A touch screen has no hover: a tap is a press and a release
   with nothing before it, so the buttons have to still be there for the tap
   after the one that showed them. */
#define SCN_PANEL_CHROME_LINGER_MS 2500

/* The state the window frame a scenario panel and the Scenario Text window
   share (scnFloatBegin, scnFloatEnd) keeps from one frame to the next. Each
   window keeps one: ScnPanelView::win and ScnTextView::win. */
struct ScnFloatWin {
    /* ImGui is holding a position for the window. */
    bool   placed;
    /* Where the content's top-left corner is, on screen, as the last frame
       left it. The move bar is above this corner, and the ImGui window
       starts the bar's height higher. A resize keeps this corner where it
       is. */
    float  atX, atY;
    /* The bar or the resize grip was being dragged last frame, and the size
       the resize drag has reached, before a snap. */
    bool   moving;
    bool   resizing;
    float  rawW, rawH;
    /* The settings window the gear opens. */
    bool   settingsOpen;
    /* The bar, the gear, the X and the grip stay up until this SDL tick. */
    Uint64 chromeUntil;
};

/* Stops what the frame was doing with the window: a drag, a resize and the
   settings. The window is placed again the next time it shows. Called when
   the window goes away: hidden, popped out, or the round ends. */
static void scnFloatStop(ScnFloatWin &s) {
    s.placed       = false;
    s.moving       = false;
    s.resizing     = false;
    s.settingsOpen = false;
}

/* The ImGui window of each window frame (by s_scnViews index, the Scenario
   Text window's at SCN_TEXT_OWNER) and the main context's frame it was last
   submitted in, so the event loop can tell a frame window under the pointer
   from any other ImGui window (scnFloatOwnsPointer). */
struct ScnFloatSeen {
    ImGuiID id;
    int     frame;
};
static ScnFloatSeen s_scnFloatSeen[SCN_POP_OWNERS];
static bool scnFloatOwnsPointer(void);

struct ScnPanelView {
    /* Filled for the script now at this position. Cleared when the script
       has no panel list, or leaves the round. */
    bool   keyed;
    char   key[SCN_PANEL_SCENARIO_LEN];   /* the rows' key, "" for none */
    char   name[SCN_PANEL_SCENARIO_LEN];  /* menu, title and confirm label */

    /* The Brains > Info Overlay toggle. */
    bool   shown;

    /* The in-game layout, same meaning as gameFrontScnPanelX/Y/Scale and
       the two gameFrontScnPanel*Alpha opacities: -1 is "never set". bgPct
       and textPct are the live opacities the settings sliders edit;
       bgAlpha and textAlpha are the stored ones. */
    int    x, y, scale, bgAlpha, textAlpha;
    int    bgPct, textPct;

    /* The window frame's state. The content is the panel square, and
       win.rawW is the side a resize has reached before the snap. */
    ScnFloatWin win;

    /* The player's choice to have the panel in an OS window of its own, and
       where that window sits, in desktop coordinates. */
    bool   popped;
    int    popX, popY, popW, popH;
    Uint64 popChromeUntil;
};
/* The entry at SCN_TEXT_OWNER is the Scenario Text window's, and only its
   name and pop-out fields (popped, popX..popH, popChromeUntil) are used:
   that window keeps the rest of its state in ScnTextView. Sharing the
   entry lets the pop-out code and the event routing treat both windows'
   pop-outs the same way. scnPanelSavePopout keeps its pop-out fields in
   [WINDOW], and scnTextPopLoad reads them back. */
static ScnPanelView s_scnViews[SCN_POP_OWNERS];

/* The Scenario Text window's state for this run of the game. Its place,
   size, two opacities (background and text), shown flag and pop-out are the
   gameFrontScnText* preferences; this
   holds what lasts only as long as the window is up or the round runs. */
struct ScnTextView {
    /* The window frame's state, the same as a panel's. The content is the
       text area. */
    ScnFloatWin win;
    /* The live opacities the settings sliders edit. alphaLoaded is false
       until bgPct and textPct are read from the preferences. */
    bool   alphaLoaded;
    int    bgPct, textPct;
    /* The kinds of line the round has shown so far. Each one has a row in
       the window from then until the round ends, so the text does not
       change size each time a line comes or goes. */
    bool   usedStatus;
    bool   usedAnnounce;
    /* The most rows each kind has taken at once this round: the status
       line's rows, and the rows of every announcement up together. */
    int    statusRows;
    int    announceRows;
    /* The round has a scenario or a mod, or has shown a line: the
       Brains > Info Overlay > Scenario Text row is listed. */
    bool   menuListed;
    /* A line has been on screen this round, and the SDL tick, in ms, it
       was last on screen: the window stays up for SCN_TEXT_SHOW_SECONDS
       after it (scnTextPrintedRecently). */
    bool   everPrinted;
    Uint64 lastPrintMs;
    /* The pop-out fields of s_scnViews[SCN_TEXT_OWNER] have been read from
       the preferences (scnTextPopLoad). */
    bool   popLoaded;
};
static ScnTextView s_scnText;

/* The scenario panels drawn this frame at their own default place at the
   left of the game view (renderScenarioPanelView), which the Scenario Text
   window's default place is worked out from (scnTextBesidePanelPlace).
   renderScenarioPanels clears it each frame before the panels are drawn,
   and the panels are drawn before the text window in the same frame, so
   the text window reads this frame's panels and does not lag a frame.
   With several panels stacked down the left, right is the right edge of
   the widest of them, and top and bottom are the highest panel's, so the
   text area is beside the first panel and clear of every panel below it. */
struct ScnPanelBeside {
    bool  have;
    float right;
    float top;
    float bottom;
};
static ScnPanelBeside s_scnPanelBeside;

static void scnTextSetShown(bool shown);

/* A texture only draws through the renderer that made it, and every pop-out
   has a renderer of its own. The shared ICON_SLOT_POPOUT slot and
   activeTilesTexture belong to one pop-out at a time, so a scenario panel
   pop-out keeps its own copies here. The Scenario Text window's pop-out
   uses only the gear. Outside ScnPanelView because a view is
   reset when its script changes, and these live as long as the renderer. */
struct ScnPanelPopTex {
    SDL_Texture  *tiles;
    SDL_Renderer *tilesRenderer;
    unsigned int  tilesGen;
    SDL_Texture  *gear;
    SDL_Renderer *gearRenderer;
};
static ScnPanelPopTex s_scnPopTex[SCN_POP_OWNERS];

/* "Pop in" and "hide" chosen inside a pop-out's own frame, done once that
   frame ends: hiding a window in the middle of its own frame would leave the
   frame half drawn to a window that is gone. */
static bool s_scnPopInReq[SCN_POP_OWNERS];
static bool s_scnHideReq[SCN_POP_OWNERS];

/* The X's confirm. One at a time: the owner it is for (-1 for none), whether
   it is up in that owner's pop-out or in the game window, a request to open
   it on the next frame of that context, a request to cancel it, and the
   "Don't ask again" box. */
static int  s_scnCloseAskOwner   = -1;
static bool s_scnCloseAskPopout  = false;
static bool s_scnCloseAskOpenNow = false;
static bool s_scnCloseAskCancel  = false;
static bool s_scnCloseDontAsk    = false;

static const ScnPanelList *scnPanelListOf(ClientSim *cs, int owner) {
    if (cs == nullptr || owner < 0 || owner >= SCN_PANEL_OWNERS) return nullptr;
    return clientSimGetScnPanelOf(cs, 0, (uint8_t)owner);
}

/* The script at a position on the round's list: the file name its rows are
   kept under and the name it is shown by. The file name is the identity: it
   is what the host loaded, and two scripts can share a display name. An old
   server that sends no list still names the attached scenario, which is
   owner 0. */
static void scnPanelIdentity(ClientSim *cs, int owner, char *key, size_t keySz,
                             char *name, size_t nameSz) {
    const char *file = "";
    const char *nm   = "";
    if (owner < clientSimGetLobbyScriptCount(cs)) {
        file = clientSimGetLobbyScriptFile(cs, owner);
        nm   = clientSimGetLobbyScriptName(cs, owner);
    }
    if (owner == 0 && file[0] == '\0' && nm[0] == '\0') {
        file = clientSimGetLobbyScenarioFileName(cs);
        nm   = clientSimGetLobbyScenarioName(cs);
    }
    SDL_snprintf(key, keySz, "%s", file[0] != '\0' ? file : nm);
    if (nm[0] == '\0') nm = file;
    if (nm[0] == '\0') nm = langGetText(STR_SCNPANEL_SETTINGS_TITLE);
    SDL_snprintf(name, nameSz, "%s", nm);
}

/* Whether the player has a way to turn a closed panel back on: the
   Brains > Info Overlay items, in the in-window bar (renderScnPanelMenuItems)
   or on macOS in the native bar, which populateMacMenuState hands the same
   rows. The Deck-style controller mode and the tablet UI draw no menu bar at
   all. Where there is no way back there is no X, and a panel hidden earlier
   shows, so nothing is lost for good. */
static bool scnPanelCanReopen(void) {
    return !uiModeIsTablet() && !uiShouldUseControllerMode();
}

static bool scnPanelEffectiveShown(const ScnPanelView &v) {
    return v.shown || !scnPanelCanReopen();
}

static bool scnPanelPopOutAvailable(void) {
#if SCN_POPOUT_BUILT
    return !uiModeIsTablet() && s_window != nullptr;
#else
    return false;
#endif
}

/* Where a view's layout reaches the preferences file, as each gesture that
   changes it ends. Two rows, as before there was more than one panel: the
   script's own row, and the [WINDOW] numbers a script with no row yet
   inherits, which follow whichever panel was touched last. */
static void scnPanelPersistLayout(const ScnPanelView &v) {
    gameFrontScnPanelX     = v.x;
    gameFrontScnPanelY     = v.y;
    gameFrontScnPanelScale = v.scale;
    gameFrontScnPanelBgAlpha   = v.bgAlpha;
    gameFrontScnPanelTextAlpha = v.textAlpha;
    gameFrontSaveWindowSettings();
    if (v.key[0] != '\0') {
        gameFrontSetScnPanelLayout(v.key, v.x, v.y, v.scale, v.bgAlpha,
                                   v.textAlpha);
    }
}

/* Where a view's pop-out choice and its OS window's place reach the
   preferences file: a script's panel under its own row, and the Scenario
   Text window in [WINDOW] (gameFrontScnTextPop*), through the debounced
   window-settings path. */
static void scnPanelSavePopout(int owner) {
    const ScnPanelView &v = s_scnViews[owner];
    if (owner == SCN_TEXT_OWNER) {
        gameFrontScnTextPopped = v.popped;
        gameFrontScnTextPopX   = v.popX;
        gameFrontScnTextPopY   = v.popY;
        gameFrontScnTextPopW   = v.popW;
        gameFrontScnTextPopH   = v.popH;
        gameFrontSaveWindowSettings();
        return;
    }
    if (v.key[0] == '\0') return;
    gameFrontSetScnPanelPopout(v.key, 0, v.popped, v.popX, v.popY, v.popW,
                               v.popH);
}

/* The view's script has gone: its list was dropped (the round ended, the
   script was removed) or another script now sits at its position. The
   pop-out is hidden, not destroyed (see popOutHide), and the popped row is
   left as it is, so the script's panel comes back popped out next time. */
static void scnPanelViewRetire(int owner) {
    if (s_popScnPanel[owner].open) popOutHideQuiet(&s_popScnPanel[owner]);
    if (s_scnCloseAskOwner == owner) s_scnCloseAskCancel = true;
    s_scnPopInReq[owner] = false;
    s_scnHideReq[owner]  = false;
    memset(&s_scnViews[owner], 0, sizeof(s_scnViews[owner]));
}

static void scnPanelViewLoad(int owner, const char *key, const char *name) {
    ScnPanelView &v = s_scnViews[owner];
    memset(&v, 0, sizeof(v));
    v.keyed = true;
    SDL_snprintf(v.key, sizeof(v.key), "%s", key);
    SDL_snprintf(v.name, sizeof(v.name), "%s", name);
    v.shown = (key[0] != '\0') ? gameFrontGetScnPanelShown(key) : true;

    /* A script with no layout row of its own takes the [WINDOW] size and
       opacities, which is the layout the player last chose. The position too
       for the round's first script, as before; the others open at the
       default corner, stacked, so two new panels do not land on each other. */
    int sx, sy, ss, sbg, stext;
    if (key[0] != '\0' &&
        gameFrontGetScnPanelLayout(key, &sx, &sy, &ss, &sbg, &stext)) {
        v.x = sx;
        v.y = sy;
        v.scale = ss;
        v.bgAlpha = sbg;
        v.textAlpha = stext;
    } else {
        v.x         = (owner == 0) ? gameFrontScnPanelX : -1;
        v.y         = (owner == 0) ? gameFrontScnPanelY : -1;
        v.scale     = gameFrontScnPanelScale;
        v.bgAlpha   = gameFrontScnPanelBgAlpha;
        v.textAlpha = gameFrontScnPanelTextAlpha;
    }
    v.bgPct   = scnOpacityClamp(v.bgAlpha);
    v.textPct = scnOpacityClamp(v.textAlpha);
    if (v.bgPct < 0) v.bgPct = SCN_BG_OPACITY_DEFAULT;
    if (v.textPct < 0) v.textPct = SCN_TEXT_OPACITY_DEFAULT;

    bool open;
    int px, py, pw, ph;
    if (key[0] != '\0' &&
        gameFrontGetScnPanelPopout(key, 0, &open, &px, &py, &pw, &ph)) {
        v.popped = open;
        v.popX = px;
        v.popY = py;
        v.popW = pw;
        v.popH = ph;
    } else {
        v.popped = false;
        v.popX = -1;
        v.popY = -1;
        v.popW = SCN_PANEL_POPOUT_DEFAULT_PX;
        v.popH = SCN_PANEL_POPOUT_DEFAULT_PX;
    }
}

/* Brings the views in line with the scripts that have a panel list now.
   Cheap, and called from both the menu and the panel pass, so whichever
   runs first in a frame sees the round as it is. */
static void scnPanelViewsSync(ClientSim *cs) {
    for (int i = 0; i < SCN_PANEL_OWNERS; i++) {
        ScnPanelView &v = s_scnViews[i];
        if (scnPanelListOf(cs, i) == nullptr) {
            if (v.keyed) scnPanelViewRetire(i);
            continue;
        }
        char key[SCN_PANEL_SCENARIO_LEN];
        char name[SCN_PANEL_SCENARIO_LEN];
        scnPanelIdentity(cs, i, key, sizeof(key), name, sizeof(name));
        if (v.keyed && strcmp(key, v.key) == 0) {
            if (strcmp(name, v.name) != 0) {
                SDL_snprintf(v.name, sizeof(v.name), "%s", name);
            }
            continue;
        }
        if (v.keyed) scnPanelViewRetire(i);
        scnPanelViewLoad(i, key, name);
    }
}

static void scnPanelViewsRetireAll(void) {
    for (int i = 0; i < SCN_PANEL_OWNERS; i++) {
        if (s_scnViews[i].keyed || s_popScnPanel[i].open) scnPanelViewRetire(i);
    }
    /* The Scenario Text window's rows and menu row belong to the round. Its
       pop-out is put away with the round's panels, and its popped choice is
       kept, so it comes back popped out in the next round. */
    if (s_popScnPanel[SCN_TEXT_OWNER].open) {
        popOutHideQuiet(&s_popScnPanel[SCN_TEXT_OWNER]);
    }
    s_scnPopInReq[SCN_TEXT_OWNER] = false;
    s_scnHideReq[SCN_TEXT_OWNER]  = false;
    if (s_scnCloseAskOwner == SCN_TEXT_OWNER) s_scnCloseAskCancel = true;
    scnFloatStop(s_scnText.win);
    s_scnText.usedStatus   = false;
    s_scnText.usedAnnounce = false;
    s_scnText.statusRows   = 0;
    s_scnText.announceRows = 0;
    s_scnText.menuListed   = false;
    s_scnText.everPrinted  = false;
    s_scnText.lastPrintMs  = 0;
}

static bool scnPanelAnyListed(void) {
    for (int i = 0; i < SCN_PANEL_OWNERS; i++) {
        if (s_scnViews[i].keyed) return true;
    }
    return false;
}

/* The menu toggle, and what the X's confirm does. Hiding takes the view off
   screen in both forms. The popped choice is kept, so turning it back on
   brings it back the way it was. */
static void scnPanelSetShown(int owner, bool shown) {
    ScnPanelView &v = s_scnViews[owner];
    v.shown = shown;
    if (v.key[0] != '\0') gameFrontSetScnPanelShown(v.key, shown);
    if (!shown) {
        scnFloatStop(v.win);
        if (s_popScnPanel[owner].open) popOutHide(&s_popScnPanel[owner]);
    }
}

/* The X, and the confirm's Close: from a pop-out's own frame the hide waits
   for that frame to end. */
static void scnPanelHideFrom(int owner, bool inPopout) {
    if (inPopout) {
        s_scnHideReq[owner] = true;
    } else if (owner == SCN_TEXT_OWNER) {
        scnTextSetShown(false);
    } else {
        scnPanelSetShown(owner, false);
    }
}

static void scnPanelRequestClose(int owner, bool inPopout) {
    if (!scnPanelCanReopen()) return;
    if (!gameFrontScnPanelCloseAsk) {
        scnPanelHideFrom(owner, inPopout);
        return;
    }
    s_scnCloseAskOwner   = owner;
    s_scnCloseAskPopout  = inPopout;
    s_scnCloseAskOpenNow = true;
    s_scnCloseAskCancel  = false;
    s_scnCloseDontAsk    = false;
}

static void scnPanelPopOut(int owner) {
    ScnPanelView &v = s_scnViews[owner];
    v.popped           = true;
    v.win.settingsOpen = false;
    scnPanelSavePopout(owner);
    /* The panel pass, or for the Scenario Text window renderScenarioText,
       opens the window on the next frame. */
}

/* The first item of both gear windows, the panel's and the Scenario Text
   window's: the button that moves the window into an OS window of its own,
   which can go to another display. Only where pop-outs are available. */
static void scnPopOutButton(int owner) {
    if (!scnPanelPopOutAvailable()) return;
    if (ImGui::Button(langGetText(STR_SCNPANEL_POP_OUT))) {
        scnPanelPopOut(owner);
    }
    imguiHandOnHover();
    ImGui::Spacing();
}

static void scnPanelPopIn(int owner) {
    ScnPanelView &v = s_scnViews[owner];
    WB_LOG_INFO(WB_LOG_CAT_GUI, "[ScnPanel] owner %d pop in; window open=%d",
                owner, s_popScnPanel[owner].open ? 1 : 0);
    v.popped     = false;
    v.win.placed = false;
    if (s_popScnPanel[owner].open) popOutHide(&s_popScnPanel[owner]);
    if (s_scnCloseAskOwner == owner && s_scnCloseAskPopout) {
        s_scnCloseAskCancel = true;
    }
    scnPanelSavePopout(owner);
}

/* Runs one SDL window call with a hint set to "0" and puts the hint back
   after. A copy of the whole previous value, whatever its length, since the
   set may free the string SDL_GetHint returned. */
template <typename Fn>
static void scnPanelWithHintOff(const char *hint, Fn call) {
    const char *prev = SDL_GetHint(hint);
    char *saved = (prev != nullptr) ? SDL_strdup(prev) : nullptr;
    SDL_SetHint(hint, "0");
    call();
    if (saved != nullptr) {
        SDL_SetHint(hint, saved);
        SDL_free(saved);
    } else {
        SDL_ResetHint(hint);
    }
}

/* Shows a window in front of the game window without handing it keyboard
   focus. The pop-out is created SDL_WINDOW_NOT_FOCUSABLE already; the hints
   cover a platform that honours one and not the other.

   Two calls, because showing without activation is not enough on its own:
   SDL's Cocoa backend orders a window shown that way *below* the key
   window, which is the game window, so the pop-out came up behind the game
   and could not be seen until the game window was moved. The raise with
   activation off is a plain order-to-front on every backend (orderFront:
   on macOS, SWP_NOACTIVATE on Windows, XRaiseWindow on X11), which puts it
   in front without making it key.

   If focus lands there anyway it goes straight back to the game window:
   input.c steers the tank only while the main window or the map overview
   has focus, so a panel window holding it would stop the tank. */
static void scnPanelShowWithoutFocus(SDL_Window *w) {
    scnPanelWithHintOff(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN,
                        [w]() { SDL_ShowWindow(w); });
    scnPanelWithHintOff(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED,
                        [w]() { SDL_RaiseWindow(w); });
    if (SDL_GetKeyboardFocus() == w && s_window != nullptr) {
        SDL_RaiseWindow(s_window);
    }
}

/* Opens, or re-shows, a view's pop-out at its saved place and size. Not
   through popOutCreate's re-show path, which raises the window and would
   give it focus. */
static bool scnPanelPopOutShow(int owner) {
    ScnPanelView &v  = s_scnViews[owner];
    PopOutWindow *pw = &s_popScnPanel[owner];
    const int w = (v.popW > 0) ? v.popW : SCN_PANEL_POPOUT_DEFAULT_PX;
    const int h = (v.popH > 0) ? v.popH : SCN_PANEL_POPOUT_DEFAULT_PX;

    if (pw->window == nullptr) {
        if (!popOutCreate(pw, v.name, w, h,
                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN |
                              SDL_WINDOW_NOT_FOCUSABLE)) {
            return false;
        }
        SDL_SetWindowMinimumSize(pw->window, SCN_PANEL_POPOUT_MIN_PX,
                                 SCN_PANEL_POPOUT_MIN_PX);
        /* This window's ImGui never changes the OS cursor. The gear and the
           X ask for a hand, and on macOS that request from a window that can
           never be key makes SDL's Cocoa code see "the wrong cursor is on
           screen" on every pointer move and rebuild the window's cursor
           rects, which re-creates its tracking area and fires a mouse-leave
           each time. ImGui then forgets where the pointer is every frame,
           and nothing in the window can be clicked. The cursor stays the
           game window's, which is the key window and the one whose cursor
           macOS shows. */
        {
            ImGuiContext *saved = ImGui::GetCurrentContext();
            ImGui::SetCurrentContext(pw->imguiCtx);
            ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
            ImGui::SetCurrentContext(saved);
        }
#ifdef _WIN32
        /* Owned by the game window, so it stays above it in the stacking
           order. Without this a full screen game window, or the Full Screen
           Map, covers the pop-out the moment the game window is clicked, and
           a pop-out on the game's own display could not be found to drag to
           another one. Owned windows stay above their owner only, not above
           other programs. Windows only: on macOS a child window moves with
           its parent, which is the opposite of what a pop-out is for. */
        if (s_window != nullptr) SDL_SetWindowParent(pw->window, s_window);
#endif
    } else {
        SDL_SetWindowTitle(pw->window, v.name);
        SDL_SetWindowSize(pw->window, w, h);
        pw->open   = true;
        pw->width  = w;
        pw->height = h;
    }

    if (v.popX != -1 || v.popY != -1) {
        SDL_SetWindowPosition(pw->window, v.popX, v.popY);
    }
    popOutRescueWindow(pw->window);
    scnPanelShowWithoutFocus(pw->window);

    /* What the window really came up at, after the OS and the rescue had
       their say, is what is remembered. */
    int x = 0, y = 0, cw = 0, ch = 0;
    SDL_GetWindowPosition(pw->window, &x, &y);
    SDL_GetWindowSize(pw->window, &cw, &ch);
    if (cw > 0 && ch > 0) {
        v.popX = x;
        v.popY = y;
        v.popW = cw;
        v.popH = ch;
        pw->width  = cw;
        pw->height = ch;
    }
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "[ScnPanel] owner %d pop-out shown at %d,%d %dx%d; flags 0x%llx",
                owner, x, y, cw, ch,
                (unsigned long long)SDL_GetWindowFlags(pw->window));
    scnPanelSavePopout(owner);
    return true;
}

/* Opens or hides a view's pop-out so that it is up exactly when want is
   true. An open that fails takes the view back into the game window, and
   that is saved. Every hide the player asks for (menu, X, Pop in) has
   closed the window before this runs, so a hide here is automatic: the
   script's list went, the window's text is not to be up, tablet mode, or
   the pop-out became unavailable. Returns whether the pop-out is up. */
static bool scnPopOutSync(int owner, bool want) {
    PopOutWindow *pw = &s_popScnPanel[owner];
    if (want && !pw->open) {
        if (!scnPanelPopOutShow(owner)) {
            s_scnViews[owner].popped = false;
            scnPanelSavePopout(owner);
        }
    } else if (!want && pw->open) {
        popOutHideQuiet(pw);
    }
    return pw->open;
}

/* The pop-out's tile sheet, on its own renderer, rebuilt when the skin or
   Tile Detail changes. Built at twice the 1x size, like the players
   pop-out's copy: the panel's drawer addresses the sheet in 1x units
   normalised against TILE_FILE_X/Y, so a sheet at any scale works. The
   attempt is recorded before it is made, so a failed build is not retried
   every frame. */
static SDL_Texture *scnPopEnsureTiles(int owner, SDL_Renderer *r) {
    ScnPanelPopTex &t = s_scnPopTex[owner];
    const unsigned int gen = sdl3DrawGetTilesGeneration();
    if (t.tilesRenderer == r && t.tilesGen == gen) return t.tiles;
    if (t.tiles) {
        SDL_DestroyTexture(t.tiles);
        t.tiles = nullptr;
    }
    t.tilesRenderer = r;
    t.tilesGen      = gen;
    SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * 2);
    if (!sheet) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET, "[ScnPanel] tileLoaderBuildSheet failed");
        return nullptr;
    }
    t.tiles = SDL_CreateTextureFromSurface(r, sheet);
    SDL_DestroySurface(sheet);
    if (!t.tiles) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "[ScnPanel] SDL_CreateTextureFromSurface failed: %s",
                     SDL_GetError());
        return nullptr;
    }
    SDL_SetTextureBlendMode(t.tiles, SDL_BLENDMODE_BLEND);
    return t.tiles;
}

static SDL_Texture *scnPopEnsureGear(int owner, SDL_Renderer *r) {
    ScnPanelPopTex &t = s_scnPopTex[owner];
    if (t.gearRenderer == r) return t.gear;
    if (t.gear) {
        SDL_DestroyTexture(t.gear);
        t.gear = nullptr;
    }
    t.gearRenderer = r;
    t.gear = imguiLoadSvgIconWhite(r, "data/ui/settings.svg", WBN_ICON_RASTER_PX);
    return t.gear;
}

/* The side of the gear and of the X. */
static float scnPanelButtonSide(float side) {
    const float b = ImMax(SCN_PANEL_BTN_MIN_PX, SCN_PANEL_BAR_PX * s_uiScale);
    return ImMin(b, side * 0.3f);
}

struct ScnPanelButtons {
    bool gearHot, gearClicked;
    bool closeHot, closeClicked;
    float gearX;    /* the gear's left edge, for the settings window */
};

/* The gear and the X, as buttons: the X in the top-right corner of the
   square and the gear just left of it. Submitted every frame whether or not
   they are drawn, so a tap lands on them even while they are hidden. A
   button fires on release, which is what a tap on a touch screen is. */
static ScnPanelButtons scnPanelSubmitButtons(ImVec2 pos, float side, float btn,
                                             bool withClose) {
    ScnPanelButtons b = {};
    const float closeX = pos.x + side - btn;
    b.gearX = withClose ? closeX - btn : closeX;

    ImGui::SetCursorScreenPos(ImVec2(b.gearX, pos.y));
    b.gearClicked = ImGui::InvisibleButton("##scnpanelsettings", ImVec2(btn, btn));
    b.gearHot     = ImGui::IsItemHovered();
    if (b.gearHot || ImGui::IsItemActive()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    if (withClose) {
        ImGui::SetCursorScreenPos(ImVec2(closeX, pos.y));
        b.closeClicked = ImGui::InvisibleButton("##scnpanelclose", ImVec2(btn, btn));
        b.closeHot     = ImGui::IsItemHovered();
        if (b.closeHot || ImGui::IsItemActive()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
    }
    return b;
}

/* Draws the two buttons scnPanelSubmitButtons placed. A pixel in from the
   right edge, since a window's draw list is clipped to the window's rect
   and art at pos.x + side would lose its last column. gearTex may be NULL:
   the art is an asset and can be missing, and the fallback is three short
   bars, a sliders shape. */
static void scnPanelDrawButtons(ImDrawList *dl, ImVec2 pos, float side,
                                float btn, bool withClose,
                                SDL_Texture *gearTex,
                                const ScnPanelButtons &b, bool gearLit) {
    const float x1      = pos.x + side - 1.0f;
    const float closeX0 = x1 - btn;
    const float gearX1  = withClose ? closeX0 : x1;
    const float gearX0  = gearX1 - btn;

    const ImU32 gearCol = (b.gearHot || gearLit)
                              ? IM_COL32(255, 255, 255, 245)
                              : IM_COL32(235, 235, 235, 170);
    const float gi = btn * 0.1f;
    if (gearTex != nullptr) {
        dl->AddImage((ImTextureID)gearTex, ImVec2(gearX0 + gi, pos.y + gi),
                     ImVec2(gearX1 - gi, pos.y + btn - gi), ImVec2(0.0f, 0.0f),
                     ImVec2(1.0f, 1.0f), gearCol);
    } else {
        const float tickH = ImMax(1.0f, btn * 0.12f);
        const float tickW = btn * 0.62f;
        const float tickX = gearX0 + btn * 0.5f - tickW * 0.5f;
        for (int i = 0; i < 3; i++) {
            const float tickY =
                pos.y + btn * (0.28f + 0.22f * (float)i) - tickH * 0.5f;
            dl->AddRectFilled(ImVec2(tickX, tickY),
                              ImVec2(tickX + tickW, tickY + tickH), gearCol);
        }
    }

    if (withClose) {
        /* Red under the pointer, the colour a window's own close box goes. */
        if (b.closeHot) {
            dl->AddRectFilled(ImVec2(closeX0, pos.y), ImVec2(x1, pos.y + btn),
                              IM_COL32(196, 43, 28, 230));
        }
        const ImU32 xCol = b.closeHot ? IM_COL32(255, 255, 255, 255)
                                      : IM_COL32(235, 235, 235, 170);
        const float in = btn * 0.3f;
        const float th = ImMax(1.5f, btn * 0.08f);
        dl->AddLine(ImVec2(closeX0 + in, pos.y + in),
                    ImVec2(x1 - in, pos.y + btn - in), xCol, th, ImDrawFlags_StrokeLegacy);
        dl->AddLine(ImVec2(x1 - in, pos.y + in),
                    ImVec2(closeX0 + in, pos.y + btn - in), xCol, th, ImDrawFlags_StrokeLegacy);
    }
}

/* The X's confirm, in the context it was asked from: the game window, or the
   pop-out whose X it was (ctxOwner). Called every frame in each context, so
   a confirm left open when its view went away is closed rather than left on
   the popup stack.

   A pop-out never has keyboard focus, so Esc and gamepad B cannot reach a
   confirm up in one. The game window's pass turns those into
   s_scnCloseAskCancel for it (renderScenarioPanels). */
static void renderScnPanelCloseConfirm(bool inPopout, int ctxOwner) {
    const bool mine = s_scnCloseAskOwner >= 0 &&
                      s_scnCloseAskPopout == inPopout &&
                      (!inPopout || s_scnCloseAskOwner == ctxOwner);
    const char *scriptName =
        !mine ? ""
        : (s_scnCloseAskOwner == SCN_TEXT_OWNER)
            ? langGetText(STR_SCNTEXT_TITLE)
            : s_scnViews[s_scnCloseAskOwner].name;

    MessageArgs targs = {};
    SDL_snprintf(targs.string1, sizeof(targs.string1), "%s", scriptName);
    char title[256];
    SDL_snprintf(title, sizeof(title), "%s###scnpanelclose",
                 langGetTextFmt(STR_SCNPANEL_CLOSE_TITLE, &targs));

    if (mine && s_scnCloseAskOpenNow) {
        ImGui::OpenPopup(title);
        s_scnCloseAskOpenNow = false;
    }

    /* Sized for a small pop-out as well as the game window: never wider
       than the window it is in, with the text wrapped to fit. */
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ds);

    /* One fade per ImGui context: the game window's, and each pop-out's,
       so two confirms never share a counter. */
    static float s_fadeScnClose[SCN_POP_OWNERS + 1] = {};
    const int fadeIdx = (inPopout && ctxOwner >= 0 &&
                         ctxOwner < SCN_POP_OWNERS) ? ctxOwner + 1 : 0;
    bool keep = true;
    bool began = ImGui::BeginPopupModal(title, &keep,
                                        ImGuiWindowFlags_AlwaysAutoResize |
                                            ImGuiWindowFlags_NoSavedSettings);
    if (began) {
        if (!mine || s_scnCloseAskCancel || s_closeAllPopups) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            if (mine) {
                s_scnCloseAskOwner  = -1;
                s_scnCloseAskCancel = false;
            }
            return;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                            imguiPopupFadeAlpha(&s_fadeScnClose[fadeIdx]));

        const float pad   = ImGui::GetStyle().WindowPadding.x;
        const float wrapW = ImMin(ds.x - pad * 4.0f,
                                  ImGui::GetFontSize() * 24.0f);
        MessageArgs bargs = {};
        SDL_snprintf(bargs.string1, sizeof(bargs.string1), "%s",
                     langGetText(STR_MENU_BRAINS));
        SDL_snprintf(bargs.string2, sizeof(bargs.string2), "%s",
                     langGetText(STR_MENU_INFO_OVERLAY));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImMax(wrapW, 1.0f));
        ImGui::TextUnformatted(langGetTextFmt(STR_SCNPANEL_CLOSE_BODY, &bargs));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::Checkbox(langGetText(STR_CTRL_PROMPT_DONTASK),
                        &s_scnCloseDontAsk);

        const int f = WBUI::DialogFooter(langGetText(STR_CANCEL),
                                         langGetText(STR_CLOSE));
        if (f == WBUI::FOOTER_CONFIRM) {
            const int owner = s_scnCloseAskOwner;
            if (s_scnCloseDontAsk) {
                gameFrontScnPanelCloseAsk = false;
                gameFrontSaveCurrentPrefs();
            }
            ImGui::CloseCurrentPopup();
            s_scnCloseAskOwner = -1;
            scnPanelHideFrom(owner, inPopout);
        } else if (f == WBUI::FOOTER_CANCEL) {
            ImGui::CloseCurrentPopup();
            s_scnCloseAskOwner = -1;
        }
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
    /* Closed by its own title-bar close box, or gone without a button:
       both are a cancel. */
    if (mine && s_scnCloseAskOwner >= 0 && (!keep || !began) &&
        !s_scnCloseAskOpenNow) {
        s_scnCloseAskOwner  = -1;
        s_scnCloseAskCancel = false;
    }
}

/* One opacity slider of a settings window, 0 to 100 percent. live is the
   value the window draws with every frame, so the slider is live; stored
   is the saved value, -1 for never set. Returns true when a drag has just
   finished on a value that is not the stored one, which the caller then
   stores and saves: only the value a drag finishes on reaches the
   preferences file. */
static bool scnOpacitySlider(const char *label, const char *id, int *live,
                             int stored) {
    char sliderLbl[128];
    SDL_snprintf(sliderLbl, sizeof(sliderLbl), "%s###%s", label, id);
    ImGui::SetNextItemWidth(SCN_PANEL_DIALOG_SLIDER_W);
    ImGui::SliderInt(sliderLbl, live, 0, 100, "%d%%");
    if (!ImGui::IsItemDeactivatedAfterEdit()) return false;
    if (*live < 0) *live = 0;
    if (*live > 100) *live = 100;
    return *live != stored;
}

/* Keep the window just begun behind an open modal dialog, such as the
   tutorial's message. The scenario windows have NoFocusOnAppearing, so when
   ImGui makes one it puts it at the front of the display order and does not
   move it behind the modal, as it does for a new window that takes focus.
   They are submitted after the modal, so the first time one is made while
   the modal is open (on the web, on every page load) it draws over the
   dialog. Called right after Begin. When no modal is open, the window keeps
   its place, so a click still brings it to the front. */
static void scnKeepBehindModal(void) {
    ImGuiWindow *modal = ImGui::GetTopMostAndVisiblePopupModal();
    if (modal == nullptr) return;
    ImGuiWindow *self = ImGui::GetCurrentWindow()->RootWindow;
    if (self == modal->RootWindow) return;
    if (ImGui::FindWindowDisplayIndex(self) >
        ImGui::FindWindowDisplayIndex(modal->RootWindow)) {
        ImGui::BringWindowToDisplayBehind(self, modal);
    }
}

/* The settings window of a scenario panel or of the Scenario Text window,
   opened by its gear. A window rather than a popup, because a popup closes
   the moment the pointer goes anywhere else and the whole point of an
   opacity control is to watch the window while it changes. Submitted after
   the window's scnFloatEnd, since one ImGui window cannot be opened inside
   another.

   Pop out (where pop-outs are available), then two sliders: the background
   opacity is the backing's real alpha, and the text opacity fades
   everything the script drew and nothing else. Empty parts stay clear, and
   the bar, the buttons and the grip keep their own alpha, so a window taken
   to zero on both sliders can still be found.

   title is the window's ImGui title with its ### id. bgId and textId are
   the sliders' ids. bgPct and textPct are the live opacities, and bgStored
   and textStored the saved ones. Returns SCN_FLOAT_BG_CHANGED and
   SCN_FLOAT_TEXT_CHANGED for each slider whose drag has just finished on a
   value that is not the saved one: the caller stores it and saves. */
#define SCN_FLOAT_BG_CHANGED   1
#define SCN_FLOAT_TEXT_CHANGED 2
static int scnFloatSettings(ScnFloatWin &s, int owner, const char *title,
                            float gearX, float gearY, const char *bgId,
                            int *bgPct, int bgStored, const char *textId,
                            int *textPct, int textStored) {
    if (!s.settingsOpen) return 0;

    /* Beside the gear the first time it is opened, and the player's to move
       after that. */
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(gearX + SCN_PANEL_DIALOG_GAP,
                                   gearY + SCN_PANEL_DIALOG_GAP),
                            ImGuiCond_Appearing);

    int changed = 0;
    if (ImGui::Begin(title, &s.settingsOpen,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_NoCollapse)) {
        /* Held inside the main window, where its title bar can be grabbed.
           Clamped every frame, since the window sizes itself to its contents
           and the main window can shrink. */
        const ImVec2 winPos  = ImGui::GetWindowPos();
        const ImVec2 winSize = ImGui::GetWindowSize();
        float keepX = winPos.x, keepY = winPos.y;
        if (keepX > display.x - winSize.x) keepX = display.x - winSize.x;
        if (keepY > display.y - winSize.y) keepY = display.y - winSize.y;
        if (keepX < 0.0f) keepX = 0.0f;
        if (keepY < 0.0f) keepY = 0.0f;
        if (keepX != winPos.x || keepY != winPos.y) {
            ImGui::SetWindowPos(ImVec2(keepX, keepY));
        }

        scnPopOutButton(owner);

        if (scnOpacitySlider(langGetText(STR_SCN_BG_OPACITY_LBL), bgId, bgPct,
                             bgStored)) {
            changed |= SCN_FLOAT_BG_CHANGED;
        }
        if (scnOpacitySlider(langGetText(STR_SCN_TEXT_OPACITY_LBL), textId,
                             textPct, textStored)) {
            changed |= SCN_FLOAT_TEXT_CHANGED;
        }
    }
    ImGui::End();
    return changed;
}

/* The bar's height (the side of the gear and the X) for content w by h.
   The bar is as tall as the buttons, which fit the content's short side. */
static float scnFloatBarHeight(float w, float h) {
    return scnPanelButtonSide(ImMin(w, h));
}

/* One frame of the window frame a scenario panel and the Scenario Text
   window share: what the caller gives (In) and what scnFloatBegin works
   out for the caller and for scnFloatEnd (Out). */
struct ScnFloatFrame {
    /* In. */
    const char *winId;      /* the ImGui window's id, "##..." */
    int    owner;           /* for the X: s_scnViews index or SCN_TEXT_OWNER */
    float  w, h;            /* the content's size this frame */
    float  wantX, wantY;    /* the content's top-left, when the frame places
                               the window: saved or default, kept on
                               screen with room above it for the bar */
    float  minW, maxW;      /* what a resize may reach */
    float  minH, maxH;
    bool   square;          /* a resize keeps w equal to h */
    bool   snapped;         /* a resize sits on a snap size: brighter edge */
    int    bgPct;           /* the background opacity, 0 to 100 */
    bool   hideFrameAtZeroOpacity;  /* see scnFloatFrameShown */

    /* Out. */
    bool   open;            /* Begin returned true: draw the content */
    ImVec2 pos;             /* the window's top-left, the bar's top-left */
    ImVec2 at;              /* the content's top-left, btn below pos */
    float  btn;             /* the bar's height */
    float  handle;          /* the grip's side */
    bool   withClose;       /* the X is there */
    ScnPanelButtons b;
    bool   moveHot, moveActive, movedNow;
    bool   resizeHot, resizeActive;
    bool   resizeDone;      /* a resize ended this frame, at w by h */
    bool   hovered;         /* the pointer is on the window */
    bool   takesInput;      /* the window takes the mouse this frame */
    bool   handlesVisible;  /* the bar, the buttons and the grip show */
    float  keepX, keepY;    /* the content's top-left, kept on screen */
    float  gearX, gearY;    /* where the settings window opens from */
};

/* Begins the window frame and submits its controls: the move bar directly
   above the content, the gear and the X on the bar's right end, and the
   resize grip in the content's bottom-right corner. The window has no title
   bar, no padding, no border and no background of its own: the caller draws
   the backing on the content only, so the strip above it for the bar stays
   clear while the bar is hidden. The bar and the grip are the only things
   that move or resize it. The caller draws its content between this and
   scnFloatEnd when f.open is true, and calls scnFloatEnd in every case.

   x, y, w and h, and the saved place and size, are the content's. The ImGui
   window is btn taller and starts btn higher: the bar is the strip above
   the content, its bottom edge on the content's top edge, so it covers
   none of the content.

   The place is the caller's to save: scnFloatBegin keeps the window inside
   the main window and gives that place in keepX and keepY, and movedNow,
   moveActive and resizeActive. A resize ended this frame gives resizeDone,
   with the size in w and h. */
static bool scnFloatBegin(ScnFloatWin &s, ScnFloatFrame &f) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    f.handle    = ImMin(SCN_PANEL_HANDLE_PX, ImMin(f.w, f.h) * 0.25f);
    f.btn       = scnFloatBarHeight(f.w, f.h);
    f.withClose = scnPanelCanReopen();
    f.b         = ScnPanelButtons();
    f.moveHot = f.moveActive = f.movedNow = false;
    f.resizeHot = f.resizeActive = f.resizeDone = false;
    f.hovered = f.handlesVisible = false;
    f.takesInput = true;
    f.keepX = s.atX;
    f.keepY = s.atY;
    f.gearX = f.gearY = 0.0f;
    const float btn   = f.btn;
    const float btnsW = f.withClose ? btn * 2.0f : btn;

    if (!s.placed) {
        ImGui::SetNextWindowPos(ImVec2(f.wantX, f.wantY - btn),
                                ImGuiCond_Always);
        s.placed = true;
        s.atX    = f.wantX;
        s.atY    = f.wantY;
    } else if (s.resizing) {
        /* A resize keeps the content's top-left corner where it is. The
           bar's height can change with the size, so the window is placed
           from that corner each frame of the resize. */
        ImGui::SetNextWindowPos(ImVec2(s.atX, s.atY - btn), ImGuiCond_Always);
    }
    ImGui::SetNextWindowSize(ImVec2(f.w, f.h + btn), ImGuiCond_Always);

    /* Who has the mouse, and the hover test. The window is NoInputs except
       while the pointer is on its bar or its grip, or while a drag that
       began there is on (scnFloatTakesInput). While it is NoInputs it is
       never ImGui's
       hovered window, io.WantCaptureMouse stays false over it, and
       sdl3ImguiMouseOverWindow skips it, so a click or the wheel on the
       content goes through to the game view. IsWindowHovered is never true
       for a NoInputs window, so the hover test is a plain rectangle test on
       the last frame's place and this frame's size, which sees the pointer
       over the content even while the clicks go through. The strip above
       the content counts only while the bar is up. When another ImGui
       window under the pointer is in front of this one (a panel, the
       settings, a menu), the pointer is not on this one. g.HoveredWindow
       skips NoInputs windows, so it can be a window behind this one:
       IsWindowAbove tells the two cases apart.
       ImGui works out the hovered window in NewFrame, from the flags of the
       last Begin, so the window takes input from the frame after the
       pointer first comes onto the bar or the grip. A press on the bar then
       makes the bar the active item, and the drag holds the input until
       the button is let go.
       The game's screen cursor follows the pointer over the whole window,
       the bar and the grip too: while the window takes the mouse, the
       event loop still hands motion and wheel events on to the game
       (scnFloatOwnsPointer). */
    const Uint64 now  = SDL_GetTicks();
    const bool   busy = s.moving || s.resizing || s.settingsOpen ||
                        s_scnCloseAskOwner == f.owner;
    bool onRect = false;
    {
        ImGuiContext &g     = *GImGui;
        ImGuiWindow  *self  = ImGui::FindWindowByName(f.winId);
        ImGuiWindow  *other = g.HoveredWindow ? g.HoveredWindow->RootWindow
                                              : nullptr;
        const bool covered = self != nullptr && other != nullptr &&
                             other != self && ImGui::IsWindowAbove(other, self);
        const bool   barUp = now < s.chromeUntil || busy;
        const float  barH  = barUp ? btn : 0.0f;
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        onRect = !covered &&
                 ImGui::IsMouseHoveringRect(ImVec2(s.atX, s.atY - barH),
                                            ImVec2(s.atX + f.w, s.atY + f.h),
                                            false);
        const bool onHandle =
            onRect && scnFloatPointerOnHandle(s.atX, s.atY, f.w, f.h, barH,
                                              f.handle, mouse.x, mouse.y);
        f.takesInput = scnFloatTakesInput(onHandle, s.moving || s.resizing);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    f.open = ImGui::Begin(f.winId, nullptr,
                          ImGuiWindowFlags_NoTitleBar |
                          ImGuiWindowFlags_NoResize |
                          ImGuiWindowFlags_NoMove |
                          ImGuiWindowFlags_NoScrollbar |
                          ImGuiWindowFlags_NoScrollWithMouse |
                          ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoFocusOnAppearing |
                          ImGuiWindowFlags_NoDocking |
                          ImGuiWindowFlags_NoNav |
                          (f.takesInput ? 0 : ImGuiWindowFlags_NoInputs));
    scnKeepBehindModal();
    /* Marked as a frame window for the event loop (scnFloatOwnsPointer). */
    if (GImGui == s_mainImguiCtx && f.owner >= 0 && f.owner < SCN_POP_OWNERS) {
        s_scnFloatSeen[f.owner].id    = ImGui::GetCurrentWindow()->ID;
        s_scnFloatSeen[f.owner].frame = ImGui::GetFrameCount();
    }
    if (!f.open) return false;

    const ImVec2 pos = ImGui::GetWindowPos();
    f.pos = pos;
    f.at  = ImVec2(pos.x, pos.y + btn);

    /* The bar and the grip are submitted every frame, drawn or not: an
       invisible button that stops being submitted stops being the active
       item, and a drag that wanders off the window would die. The bar runs
       from the left edge up to the buttons. */
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton("##scnpanelmove",
                           ImVec2(ImMax(f.w - btnsW, 1.0f), btn));
    f.moveHot    = ImGui::IsItemHovered();
    f.moveActive = ImGui::IsItemActive();
    if (f.moveHot || f.moveActive) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
    /* movedNow: the bar drag moved the window this frame. A press on the
       bar with no movement does not count as a move. */
    if (f.moveActive) {
        const ImVec2 drag = ImGui::GetIO().MouseDelta;
        if (drag.x != 0.0f || drag.y != 0.0f) {
            ImGui::SetWindowPos(ImVec2(pos.x + drag.x, pos.y + drag.y));
            f.movedNow = true;
        }
    }
    s.moving = f.moveActive;

    /* The gear and the X sit on the bar, and the settings open from the
       bar's top edge. */
    f.b     = scnPanelSubmitButtons(pos, f.w, btn, f.withClose);
    f.gearX = f.b.gearX;
    f.gearY = pos.y;
    if (f.b.gearClicked) s.settingsOpen = !s.settingsOpen;
    if (f.b.closeClicked) scnPanelRequestClose(f.owner, false);

    ImGui::SetCursorScreenPos(ImVec2(f.at.x + f.w - f.handle,
                                     f.at.y + f.h - f.handle));
    ImGui::InvisibleButton("##scnpanelresize", ImVec2(f.handle, f.handle));
    f.resizeHot    = ImGui::IsItemHovered();
    f.resizeActive = ImGui::IsItemActive();
    if (f.resizeHot || f.resizeActive) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
    }
    if (ImGui::IsItemActivated()) {
        s.rawW = f.w;
        s.rawH = f.h;
    }
    if (f.resizeActive) {
        const ImVec2 drag = ImGui::GetIO().MouseDelta;
        if (f.square) {
            /* The square stays square: whichever axis moved further. */
            s.rawW += (fabsf(drag.x) >= fabsf(drag.y)) ? drag.x : drag.y;
            s.rawW  = ImClamp(s.rawW, f.minW, f.maxW);
            s.rawH  = s.rawW;
        } else {
            /* Width and height each follow the pointer: the window is a
               rectangle of any shape. */
            s.rawW = ImClamp(s.rawW + drag.x, f.minW, f.maxW);
            s.rawH = ImClamp(s.rawH + drag.y, f.minH, f.maxH);
        }
    }
    f.resizeDone = ImGui::IsItemDeactivated();
    s.resizing   = f.resizeActive;

    /* The bar, the buttons and the grip show while the pointer is on the
       window, for a while after it leaves (a touch has no hover), while one
       of them is being dragged, and while the settings window or the close
       confirm is up. The strip above the content counts as the window only
       while the bar is up: see the hit test hole below. */
    f.hovered = onRect;
    if (f.hovered) s.chromeUntil = now + SCN_PANEL_CHROME_LINGER_MS;
    f.handlesVisible = now < s.chromeUntil || f.moveActive ||
                       f.resizeActive || s.settingsOpen ||
                       s_scnCloseAskOwner == f.owner;

    /* Kept inside the main window. keepX/keepY are the content's top-left
       corner: the window's less the bar. The bar is kept on screen as well,
       so the content's top is never less than btn from the main window's
       top. */
    const ImVec2 moved = ImGui::GetWindowPos();
    float keepX = moved.x, keepY = moved.y + btn;
    if (keepX > display.x - f.w) keepX = display.x - f.w;
    if (keepY > display.y - f.h) keepY = display.y - f.h;
    if (keepX < 0.0f) keepX = 0.0f;
    if (keepY < btn) keepY = btn;
    if (keepX != moved.x || keepY - btn != moved.y) {
        ImGui::SetWindowPos(ImVec2(keepX, keepY - btn));
    }
    s.atX   = keepX;
    s.atY   = keepY;
    f.keepX = keepX;
    f.keepY = keepY;

    /* While the bar is hidden, the strip above the content is a hole in the
       window for the hit test: the pointer there does not bring the bar up,
       and a click or a tap there goes to the game, as it would with no
       window. ImGui finds the hovered window in NewFrame, from the hole the
       last frame left, and sdl3ImguiMouseOverWindow honours the same hole.
       It matters only while the window takes the mouse (the pointer on the
       grip with the bar hidden). Begin clears the hole each frame. */
    if (!f.handlesVisible) {
        ImGui::SetWindowHitTestHole(ImGui::GetCurrentWindow(),
                                    ImGui::GetWindowPos(), ImVec2(f.w, btn));
    }

    /* Everything is drawn at pos, where Begin put the window this frame,
       and not at keepX/keepY. SetWindowPos moves the window at once, but
       the draw list keeps the clip rect Begin worked out at pos, so a drag
       would put the content one drag step past the clip rect and cut off
       its trailing edge. The move shows from the next frame. */
    return true;
}

/* Draws the frame over the content and ends the window: the faint edge
   round the content, the bar with the gear and the X, and the grip, then
   ImGui's End. Called after every scnFloatBegin, open or not. */
static void scnFloatEnd(const ScnFloatWin &s, const ScnFloatFrame &f) {
    if (f.open) {
        ImDrawList *dl  = ImGui::GetWindowDrawList();
        const ImVec2 at = f.at;
        const ImVec2 pos = f.pos;
        const float  btn = f.btn;

        /* The edge and the grip: with hideFrameAtZeroOpacity, at 0%
           background opacity only while the pointer is on the window or a
           drag is on (scnFloatFrameShown). */
        const bool frameShown =
            scnFloatFrameShown(f.hideFrameAtZeroOpacity, f.bgPct, f.hovered,
                               f.moveActive, f.resizeActive);

        /* The edge round the content, a shade brighter while a resize sits
           on a snap size. A pixel in from the far corner, since the draw
           list is clipped to the window's rect. */
        if (frameShown) {
            dl->AddRect(at, ImVec2(at.x + f.w - 1.0f, at.y + f.h - 1.0f),
                        f.snapped ? IM_COL32(140, 220, 255, 110)
                                  : IM_COL32(255, 255, 255, 40));
        }

        if (f.handlesVisible) {
            /* The title bar, grey, right across the strip above the
               content: the drag area. Its dark line is on its own last row
               of pixels, so it does not cover the content either. The
               buttons sit on its right end with no plate of their own. */
            const ImU32 barCol = (f.moveHot || f.moveActive)
                                     ? IM_COL32(150, 150, 150, 235)
                                     : IM_COL32(112, 112, 112, 205);
            dl->AddRectFilled(pos, ImVec2(pos.x + f.w - 1.0f, pos.y + btn),
                              barCol);
            dl->AddLine(ImVec2(pos.x, pos.y + btn - 1.0f),
                        ImVec2(pos.x + f.w - 1.0f, pos.y + btn - 1.0f),
                        IM_COL32(0, 0, 0, 90), 1.0f, ImDrawFlags_StrokeLegacy);

            scnPanelDrawButtons(dl, pos, f.w, btn, f.withClose,
                                s_iconScnPanelGear[activeIconSlot()], f.b,
                                s.settingsOpen);

            /* The resize grip: three diagonals stepping out of the
               content's bottom-right corner. Its button is submitted every
               frame all the same, so it takes the mouse when not drawn. */
            if (frameShown) {
                const ImU32 resizeCol = (f.resizeHot || f.resizeActive)
                                            ? IM_COL32(255, 255, 255, 200)
                                            : IM_COL32(255, 255, 255, 110);
                const float brX = at.x + f.w - 1.0f;
                const float brY = at.y + f.h - 1.0f;
                for (int i = 1; i <= 3; i++) {
                    const float off = f.handle * (float)i / 3.5f;
                    dl->AddLine(ImVec2(brX - off, brY),
                                ImVec2(brX, brY - off), resizeCol, 1.0f, ImDrawFlags_StrokeLegacy);
                }
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

/* One view, in the game window. stack is how many views were placed ahead
   of it this frame, which is where a view with no saved position opens:
   below the ones before it down the left of the game view (or the right,
   when the default size does not fit at the left). */
static void renderScenarioPanelView(ClientSim *cs, int owner, int stack) {
    ScnPanelView &v = s_scnViews[owner];

    /* The game's own zoom, as the pixels it comes out at on screen: in
       Custom zoom the game is drawn at the integer zoom and blitted at a
       fractional scale, so the two multiply. */
    int rawZoom = sdl3DrawGetZoomFactor();
    if (rawZoom < 1) rawZoom = 1;
    float gameScale = 1.0f;
    sdl3DrawGetGameRect(nullptr, nullptr, nullptr, nullptr, &gameScale);
    if (gameScale <= 0.0f) gameScale = 1.0f;
    const float scale = (float)rawZoom * gameScale;

    /* The size the zoom alone gives the panel, which the player's own scale
       is a percent of. */
    const float baseSide = (float)SCN_PANEL_UNITS * scale;
    const ImVec2 display = ImGui::GetIO().DisplaySize;

    /* The game view, in render pixels, which the default place is worked
       out from. */
    const float inset = SCN_PANEL_DEFAULT_INSET * scale;
    bool  haveView = false;
    float rx0 = 0.0f, ry0 = 0.0f, rx1 = 0.0f, ry1 = 0.0f;
    {
        float gx, gy, gw, gh, gtw, gth;
        haveView =
            sdl3DrawGetMainViewGameRect(&gx, &gy, &gw, &gh, &gtw, &gth) &&
            sdl3DrawGameToRenderCoords(gx, gy, &rx0, &ry0) &&
            sdl3DrawGameToRenderCoords(gx + gw, gy + gh, &rx1, &ry1);
    }

    /* The move bar sits directly above the square, so the default square's
       top is kept at least the bar's height below the menu bar's bottom
       (or the main window's top, with no menu bar). The bar is never taller
       than scnPanelButtonSide gives a very large square, so that height is
       the room kept. The menu bar is submitted earlier in the frame, so its
       window is up to date here. */
    float menuBottom = 0.0f;
    {
        ImGuiWindow *menu = ImGui::FindWindowByName("##MainMenuBar");
        if (menu != nullptr && menu->Active && !menu->Hidden) {
            menuBottom = menu->Pos.y + menu->Size.y;
        }
    }
    const float defTop = menuBottom + scnPanelButtonSide(FLT_MAX);

    /* The default, used for whichever of size and place the player has not
       saved: the top-left of the game view at 230.4 screen pixels at every
       zoom, or a smaller cardinal size where that does not fit
       (scnPanelDefaultPlace). When nothing fits, the older default:
       100 percent at the top-right. The percent is a float because it is
       often not a whole number (22.5 at zoom 8). */
    float defPct = 100.0f;
    float leftX  = 0.0f;
    float leftY  = 0.0f;
    const bool atLeft =
        haveView &&
        scnPanelDefaultPlace(rx0, ry0, rx1, ry1, display.x, display.y,
                             baseSide, inset, defTop, scnPanelCardinals,
                             sizeof(scnPanelCardinals) / sizeof(int),
                             &leftX, &leftY, &defPct);
    if (!atLeft) defPct = 100.0f;

    /* What the drag may reach: big enough for its handles, small enough for
       the display with the bar above it, and inside the percent range the
       preference holds. */
    float sideMin = ImMax(SCN_PANEL_MIN_PX,
                          baseSide * (float)SCN_PANEL_SCALE_MIN / 100.0f);
    float sideMax = ImMin(ImMin(display.x,
                                display.y - scnPanelButtonSide(display.y)),
                          baseSide * (float)SCN_PANEL_SCALE_MAX / 100.0f);
    if (sideMax < SCN_PANEL_MIN_PX) sideMax = SCN_PANEL_MIN_PX;
    if (sideMin > sideMax) sideMin = sideMax;

    const float percent = (v.scale >= 0) ? (float)v.scale : defPct;
    float side = baseSide * percent / 100.0f;

    /* True while the resize drag sits on a cardinal size; the border shows
       it. Accumulate raw, show snapped. */
    bool snapped = false;
    if (v.win.resizing) {
        side = v.win.rawW;
        for (size_t i = 0; i < sizeof(scnPanelCardinals) / sizeof(int); i++) {
            const float cardinal =
                baseSide * (float)scnPanelCardinals[i] / 100.0f;
            if (fabsf(side - cardinal) <= SCN_PANEL_SNAP_PX) {
                side    = cardinal;
                snapped = true;
                break;
            }
        }
    }
    if (side < sideMin) side = sideMin;
    if (side > sideMax) side = sideMax;

    /* The bar's height, from this frame's side only, so it is known before
       the frame begins (scnFloatBegin works it out the same way). */
    const float btn = scnFloatBarHeight(side, side);

    /* Where it goes when nothing has been saved: the top-left of the game
       view, inset a little, or the top-right when the default size did not
       fit there; below any view already placed there, with room between
       them for this one's bar. Never so high that the bar is under the menu
       bar. */
    float defX = inset;
    float defY = inset;
    if (atLeft) {
        defX = leftX;
        defY = leftY;
    } else if (haveView) {
        defX = rx1 - side - inset;
        defY = ry0 + inset;
    }
    if (defY < defTop) defY = defTop;
    defY += (float)stack * (side + inset + btn);

    /* x, y and scale, and the saved gameFrontScnPanel* settings, are the
       panel square's: the frame's content. A position saved on a larger
       display is brought inside this one, with room above the square for
       the bar. */
    float wantX = (v.x >= 0) ? (float)v.x : defX;
    float wantY = (v.y >= 0) ? (float)v.y : defY;
    if (wantX > display.x - side) wantX = display.x - side;
    if (wantY > display.y - side) wantY = display.y - side;
    if (wantX < 0.0f) wantX = 0.0f;
    if (wantY < btn) wantY = btn;

    /* A panel the player has never moved (no x and no y kept) is at its
       default place, which it follows from frame to frame (see everMoved
       below). When that place is at the left of the view, the Scenario
       Text window may open beside it. */
    if (atLeft && v.x < 0 && v.y < 0) {
        const float right = wantX + side;
        if (!s_scnPanelBeside.have || wantY < s_scnPanelBeside.top) {
            s_scnPanelBeside.top    = wantY;
            s_scnPanelBeside.bottom = wantY + side;
        }
        s_scnPanelBeside.right = s_scnPanelBeside.have
                                     ? ImMax(s_scnPanelBeside.right, right)
                                     : right;
        s_scnPanelBeside.have = true;
    }

    /* The window frame, shared with the Scenario Text window: a square,
       resized by whichever axis moved further and snapped to the cardinal
       sizes above, and its edge on every frame at any opacity. */
    char winId[32];
    SDL_snprintf(winId, sizeof(winId), "##scenariopanel%d", owner);
    ScnFloatFrame f = {};
    f.winId   = winId;
    f.owner   = owner;
    f.w       = side;
    f.h       = side;
    f.wantX   = wantX;
    f.wantY   = wantY;
    f.minW    = sideMin;
    f.maxW    = sideMax;
    f.minH    = sideMin;
    f.maxH    = sideMax;
    f.square  = true;
    f.snapped = snapped;
    f.bgPct   = v.bgPct;
    f.hideFrameAtZeroOpacity = false;
    if (scnFloatBegin(v.win, f)) {
        /* A resize saves the size as a percent of the size the zoom alone
           gives. */
        if (f.resizeDone) {
            int pct = (int)lroundf(side / baseSide * 100.0f);
            if (pct < SCN_PANEL_SCALE_MIN) pct = SCN_PANEL_SCALE_MIN;
            if (pct > SCN_PANEL_SCALE_MAX) pct = SCN_PANEL_SCALE_MAX;
            if (pct != v.scale) {
                v.scale = pct;
                scnPanelPersistLayout(v);
            }
        }

        /* The place is saved, through the debounced window-settings path,
           only once the player has moved the panel with its bar. After that
           it is saved again when it changes, also when it is pushed inside a
           smaller main window. A panel never moved keeps no place: it is put
           at its default place again each frame, so it follows the game
           view when the main window or the zoom changes. A resize alone
           does not fix the place: the resize keeps the top-left corner, and
           that corner is the default place. */
        const bool everMoved = v.x >= 0 || v.y >= 0;
        if ((f.movedNow || everMoved) &&
            ((int)f.keepX != v.x || (int)f.keepY != v.y)) {
            v.x = (int)f.keepX;
            v.y = (int)f.keepY;
            scnPanelPersistLayout(v);
        }
        if (!everMoved && !f.movedNow && !f.moveActive && !f.resizeActive) {
            v.win.placed = false;
        }

        /* The backing, on the square only. */
        ImDrawList *dl  = ImGui::GetWindowDrawList();
        const ImVec2 sq = f.at;
        dl->AddRectFilled(sq, ImVec2(sq.x + side, sq.y + side),
                          IM_COL32(0, 0, 0, scnBackingAlpha(v.bgPct)));

        /* The script's drawing, at the side the square is on screen and the
           player's text opacity. No backing from the drawer: the backing
           above is this panel's. */
        const ScnPanelList *list = scnPanelListOf(cs, owner);
        if (list != nullptr && list->count > 0) {
            ScnPanelDrawEnv env;
            scnPanelEnvFill(cs, &env);
            env.scale      = side / (float)SCN_PANEL_UNITS;
            env.alpha      = (float)v.textPct / 100.0f;
            env.tiles      = (void *)sdl3DrawGetTilesTexture();
            scnPanelDraw(list, sq.x, sq.y, &env);
        }
    }
    scnFloatEnd(v.win, f);

    char title[SCN_PANEL_SCENARIO_LEN + 32];
    SDL_snprintf(title, sizeof(title), "%s###scnpanelsettings%d", v.name, owner);
    const int changed =
        scnFloatSettings(v.win, owner, title, f.gearX, f.gearY, "scnBgAlpha",
                         &v.bgPct, v.bgAlpha, "scnTextAlpha", &v.textPct,
                         v.textAlpha);
    if (changed & SCN_FLOAT_BG_CHANGED) v.bgAlpha = v.bgPct;
    if (changed & SCN_FLOAT_TEXT_CHANGED) v.textAlpha = v.textPct;
    if (changed != 0) scnPanelPersistLayout(v);
}

/* Every script's panel in the game window, and the opening and closing of
   their pop-outs. The pop-outs themselves draw after the game window's frame
   (renderScenarioPanelPopOuts). */
static void renderScenarioPanels(ClientSim *cs) {
    scnPanelViewsSync(cs);
    s_scnPanelBeside.have = false;

    /* Tablet mode maps the square into a slot of its own
       (sdl3imgui_tablet.cpp), so no view here, grips, pop-outs and all. */
    const bool tablet = uiModeIsTablet();

    /* Esc and gamepad B cancel a confirm up in a pop-out, which never has
       keyboard focus of its own. */
    /* A confirm asked from a pop-out that is no longer up has no frame left
       to close it in, so it is dropped here. */
    if (s_scnCloseAskOwner >= 0 && s_scnCloseAskPopout &&
        !s_popScnPanel[s_scnCloseAskOwner].open) {
        s_scnCloseAskOwner   = -1;
        s_scnCloseAskOpenNow = false;
        s_scnCloseAskCancel  = false;
    }
    if (s_scnCloseAskOwner >= 0 && s_scnCloseAskPopout &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
         (inputGamepadIsConnected() &&
          ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))) {
        s_scnCloseAskCancel = true;
    }

    if (cs != nullptr && !tablet) ensureWbnIconsLoaded();

    int stack = 0;
    for (int i = 0; i < SCN_PANEL_OWNERS; i++) {
        ScnPanelView &v  = s_scnViews[i];
        PopOutWindow *pw = &s_popScnPanel[i];
        const ScnPanelList *list = scnPanelListOf(cs, i);
        const bool shown = v.keyed && cs != nullptr && !tablet &&
                           scnPanelEffectiveShown(v) && list != nullptr;

        /* A pop-out stays up while the script has a list at all, even an
           empty one, so a script that clears and redraws its panel does not
           make an OS window blink. */
        scnPopOutSync(i, shown && v.popped && scnPanelPopOutAvailable());

        /* In the game window, only while there is something to draw, which
           is how the single panel always behaved. */
        if (shown && !pw->open && list->count > 0) {
            renderScenarioPanelView(cs, i, stack);
            stack++;
        } else {
            scnFloatStop(v.win);
        }
    }

    renderScnPanelCloseConfirm(false, -1);
}

/* The gear and the X of a pop-out, the scenario panel's or the Scenario
   Text window's, in the top-right corner of the rectangle at pos that is
   width across. shortSide is that rectangle's shorter side, which sets the
   buttons' size. They show while the pointer is on the window and a while
   after, and while the gear's menu or the X's confirm is up. The gear
   opens a menu with Pop in, which is the way back into the game window.
   Also draws the X's confirm when it was asked from this pop-out. */
static void scnPopOutButtons(int owner, ImVec2 pos, float width,
                            float shortSide, SDL_Texture *gear) {
    ScnPanelView &v = s_scnViews[owner];
    ImDrawList *dl  = ImGui::GetWindowDrawList();

    const float btn       = scnPanelButtonSide(shortSide);
    const bool  withClose = scnPanelCanReopen();
    const ScnPanelButtons b = scnPanelSubmitButtons(pos, width, btn, withClose);
    if (b.gearClicked) ImGui::OpenPopup("##scnpopmenu");
    if (b.closeClicked) scnPanelRequestClose(owner, true);

    const Uint64 now = SDL_GetTicks();
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem |
                               ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
        v.popChromeUntil = now + SCN_PANEL_CHROME_LINGER_MS;
    }
    const bool menuUp = ImGui::IsPopupOpen("##scnpopmenu");
    if (now < v.popChromeUntil || menuUp || s_scnCloseAskOwner == owner) {
        /* A plate under the buttons, since there is no bar here for them to
           sit on and the script may have drawn anything under them. */
        const float btnsW = withClose ? btn * 2.0f : btn;
        dl->AddRectFilled(ImVec2(pos.x + width - 1.0f - btnsW, pos.y),
                          ImVec2(pos.x + width - 1.0f, pos.y + btn),
                          IM_COL32(40, 40, 40, 200));
        scnPanelDrawButtons(dl, pos, width, btn, withClose, gear, b, menuUp);
    }

    /* The gear's settings here are the way back in. */
    if (ImGui::BeginPopup("##scnpopmenu")) {
        if (ImGui::MenuItem(langGetText(STR_SCNPANEL_POP_IN))) {
            s_scnPopInReq[owner] = true;
        }
        ImGui::EndPopup();
    }

    renderScnPanelCloseConfirm(true, owner);
}

/* One view's pop-out frame: the square as large as the window allows,
   centred with black bars on the long side, drawn the way the game window
   draws it but at full opacity, with the gear and the X in its top-right
   corner. */
static void renderScenarioPanelPopOut(ClientSim *cs, int owner) {
    PopOutWindow *pw = &s_popScnPanel[owner];
    if (!pw->open || !pw->window) return;

    /* Ahead of the ImGui frame, like the overview's sheet: both are built on
       this pop-out's renderer. */
    SDL_Texture *tiles = scnPopEnsureTiles(owner, pw->renderer);
    SDL_Texture *gear  = scnPopEnsureGear(owner, pw->renderer);

    if (!popOutBeginFrame(pw)) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
    popOutBeginContent();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    const ImVec2 ds   = ImGui::GetIO().DisplaySize;
    const float  side = floorf(ImMin(ds.x, ds.y));
    const ImVec2 pos(floorf((ds.x - side) * 0.5f), floorf((ds.y - side) * 0.5f));
    ImDrawList *dl = ImGui::GetWindowDrawList();

    const ScnPanelList *list = scnPanelListOf(cs, owner);
    if (list != nullptr && list->count > 0 && side > 0.0f) {
        ScnPanelDrawEnv env;
        scnPanelEnvFill(cs, &env);
        env.scale      = side / (float)SCN_PANEL_UNITS;
        env.alpha      = 1.0f;
        env.tiles      = (void *)tiles;
        scnPanelDraw(list, pos.x, pos.y, &env);
    }
    if (side > 1.0f) {
        dl->AddRect(pos, ImVec2(pos.x + side - 1.0f, pos.y + side - 1.0f),
                    IM_COL32(255, 255, 255, 40));
    }

    scnPopOutButtons(owner, pos, side, side, gear);

    popOutEndContent(pw);
    popOutEndFrame(pw);
}

static void renderScenarioTextPopOut(ClientSim *cs);

/* Every scenario pop-out's frame, the panels' and the Scenario Text
   window's, then the hides and Pop ins chosen inside them. */
static void renderScenarioPanelPopOuts(ClientSim *cs) {
    for (int i = 0; i < SCN_PANEL_OWNERS; i++) {
        renderScenarioPanelPopOut(cs, i);
    }
    renderScenarioTextPopOut(cs);
    for (int i = 0; i < SCN_POP_OWNERS; i++) {
        const bool live = (i == SCN_TEXT_OWNER) || s_scnViews[i].keyed;
        if (s_scnHideReq[i]) {
            s_scnHideReq[i]  = false;
            s_scnPopInReq[i] = false;
            if (i == SCN_TEXT_OWNER) scnTextSetShown(false);
            else if (live) scnPanelSetShown(i, false);
        }
        if (s_scnPopInReq[i]) {
            s_scnPopInReq[i] = false;
            if (live) scnPanelPopIn(i);
        }
    }
}

/* The pop-outs' textures go before the renderers they were made on, and the
   views with the game. Called from sdl3ImguiCleanup, which keeps the
   renderers (see popOutCreate) and lets the textures be made again on them. */
static void scnPanelViewsCleanup(void) {
    for (int i = 0; i < SCN_POP_OWNERS; i++) {
        ScnPanelPopTex &t = s_scnPopTex[i];
        if (t.tiles) SDL_DestroyTexture(t.tiles);
        if (t.gear) SDL_DestroyTexture(t.gear);
        t = {};
        memset(&s_scnViews[i], 0, sizeof(s_scnViews[i]));
        s_scnPopInReq[i] = false;
        s_scnHideReq[i]  = false;
    }
    memset(&s_scnText, 0, sizeof(s_scnText));
    s_scnCloseAskOwner   = -1;
    s_scnCloseAskOpenNow = false;
    s_scnCloseAskCancel  = false;
}

/* Brains > Info Overlay: one checkbox per script that has a panel this
   round, labelled with the script's name, and one for the Scenario Text
   window while the round has a scenario or a mod. */
static void renderScnPanelMenuItems(bool afterBrains) {
    if ((!scnPanelAnyListed() && !s_scnText.menuListed) ||
        !scnPanelCanReopen()) {
        return;
    }
    if (afterBrains) ImGui::Separator();
    if (ImGui::BeginMenu(langGetText(STR_MENU_INFO_OVERLAY))) {
        for (int i = 0; i < SCN_PANEL_OWNERS; i++) {
            const ScnPanelView &v = s_scnViews[i];
            if (!v.keyed) continue;
            char lbl[SCN_PANEL_SCENARIO_LEN + 24];
            SDL_snprintf(lbl, sizeof(lbl), "%s##scnpanelshown%d", v.name, i);
            if (ImGui::MenuItem(lbl, nullptr, v.shown)) {
                scnPanelSetShown(i, !v.shown);
            }
        }
        if (s_scnText.menuListed) {
            char lbl[128];
            SDL_snprintf(lbl, sizeof(lbl), "%s##scntextshown",
                         langGetText(STR_SCNTEXT_TITLE));
            if (ImGui::MenuItem(lbl, nullptr, gameFrontScnTextShown)) {
                scnTextSetShown(!gameFrontScnTextShown);
            }
        }
        ImGui::EndMenu();
    }
}

/* -------------------------------------------------------
 * The Scenario Text window
 *
 * The two lines of text a scenario or mod shows: the status
 * line (game.status), which stays up until it is changed,
 * and the announcement (game.announce), which stays up for
 * the seconds the script asked for. Both are drawn in one
 * window, the Scenario Text window, and not at a place on
 * the game view. The window has the same window frame as a
 * script's scenario panel, from the same code (scnFloatBegin
 * and scnFloatEnd): no title bar, a grey bar above the text
 * while the pointer is on it to drag it by, a gear that
 * opens the same settings (scnFloatSettings), an X that
 * hides it (with the same confirm), and a grip in the
 * bottom-right corner. Unlike the panel it is a rectangle,
 * the grip changes its width and its height separately, at
 * 0% background opacity its edge and grip show only while
 * the pointer is on it (scnFloatFrameShown). Like the panel,
 * it takes a click only on its bar and its grip
 * (scnFloatTakesInput): a click or the wheel on the text
 * goes through to the game view under it, and the game's
 * screen cursor follows the pointer over the whole window
 * (scnFloatOwnsPointer).
 *
 * The X turns off Brains > Info Overlay > Scenario Text,
 * and that menu item turns it back on. Its place, size,
 * two opacities and shown flag are kept in [WINDOW] in the
 * preferences file (gameFrontScnText*). With no place kept
 * it opens beside a scenario panel that is at its own
 * default place, filling the room to the game view's right
 * edge (scnTextBesidePanelPlace in scenario_panel_draw.h),
 * and otherwise at the top middle of the game view. With no
 * background opacity kept it has no backing
 * (SCN_TEXT_WINDOW_BG_OPACITY_DEFAULT).
 *
 * The lines are laid out in a source rectangle in panel
 * units, as wide as the widest row, and scaled into the
 * window with one factor for both axes, as large as the
 * window allows up to a letter height cap, and centred in it
 * (scnTextArrange, and scnTextFitRectHeld in
 * scenario_panel_draw.h, which has the rule). The script's
 * own rows are kept; a line is broken into even rows at its
 * spaces only when it does not fit across even at the
 * smallest letter height (scnTextWrapBalanced). A word is
 * never broken inside; a single word too wide even then is
 * drawn smaller, down to a letter floor, so it fits. A line
 * with no space in a language written without spaces is
 * broken between characters (scnTextBreakUnspaced). The
 * status line is centred across. The announcement keeps the
 * share across the window that its position named
 * (scnTextAcrossSpan), and the share down is not used: it
 * is always on its own row, under the status line.
 *
 * The window is up while the player has it shown and there
 * is a line to show, and for SCN_TEXT_SHOW_SECONDS after a
 * line was last on screen, so the player can move and
 * resize it then. Turning it on in the menu does not show it
 * (scnTextWindowShown in scenario_panel_draw.h). After that
 * no empty window stays on the game view.
 * With no line it draws no lines and no backing. Its edge
 * follows the frame's rule: at 0% background opacity only
 * while the pointer is on it, and above 0% always, as a
 * panel's edge does. While the pointer is on it, the bar,
 * the gear, the X, the grip and the faint edge show, at any
 * background opacity, so the player can see its size. Its
 * size with no line is the saved
 * size, or with none saved, the size for the rows the round
 * has used so far, or for one row when it has used none. A
 * window with no line never saves its size or its place by
 * itself (scnTextSavePlace). It also stays up while it is
 * being dragged or its settings are open.
 *
 * The gear's settings have Pop out first, as a panel's do,
 * which moves the window into an OS window of its own. That
 * window is built as a panel's pop-out is (s_popScnPanel at
 * SCN_TEXT_OWNER, scnPanelPopOutShow, scnPopOutButtons): the
 * lines fitted into the whole OS window the same way, at the
 * player's background and text opacity, up by the same rule
 * as the window here (scnTextWindowShown) and blank with no
 * line, and a gear with Pop in and an X in its top-right
 * corner. While it is up, the window here is not drawn.
 * Closing the OS window is a Pop in. Round end, a disconnect,
 * tablet mode and the web put it away and keep the choice,
 * as they do for a panel. The choice and the OS window's
 * place are kept in [WINDOW] "Scenario Text Popout".
 *
 * Tablet mode has no windows to drag: there the same
 * layout is drawn in a fixed rectangle at the top middle of
 * tablet mode's own game view, the size the zoom gives it.
 *
 * The bytes are the script's own and are not localised.
 * ------------------------------------------------------- */

/* The smallest the window is ever drawn, in screen pixels: room for the
   bar's two buttons and the grip. 32 high is the scenario panel's own
   smallest side, so the buttons (scnPanelButtonSide) are no smaller than
   the panel's. */
#define SCN_TEXT_MIN_W_PX 64.0f
#define SCN_TEXT_MIN_H_PX 32.0f

/* How many seconds the Scenario Text window stays up after a line was last
   on screen in it. After that, with no line and nothing the player is doing
   with it, the window is not drawn, so no empty bar stays on the game view
   (scnTextPrintedRecently). Change this number to keep it up longer or
   shorter. */
#define SCN_TEXT_SHOW_SECONDS 5

/* The window's size before the player resizes it, in the classic 15 by 15
   view, as a share of its size elsewhere. That view is 240 units high, where
   a 20-unit line and its status line take a fifth of it between them; the
   full screen map is far larger. The text is fitted into the window, so a
   smaller window is smaller text. */
#define SCN_TEXT_CLASSIC_SHARE (13.0f / 20.0f)

/* The most bytes a status line or an announcement is drawn from once its
   tokens are written out: a phrase token is a sentence or two, in a
   language that may take three bytes a letter. */
#define SCN_LINE_EXPANDED_MAX 768

/* One announcement as this frame draws it: its text with the tokens written
   out and its rows broken to fit, its centre across (0 to 1) and how far
   through its fade it is (1 full, 0 gone). */
typedef struct ScnTextLine {
    char  text[SCN_LINE_EXPANDED_MAX];
    float share;
    float fade;
} ScnTextLine;

/* The last of an announcement's life spent fading, in ticks. Long enough to
   read as going rather than as cut off; ticks run at a hundred a second, so
   this is a third of one. */
#define SCN_ANNOUNCE_FADE_TICKS 33u

/* The menu toggle, and what the X's confirm does. Hiding takes the window
   off screen in both forms, as a panel's hide does (scnPanelSetShown). The
   popped choice is kept, so turning it back on brings it back the way it
   was. */
static void scnTextSetShown(bool shown) {
    gameFrontScnTextShown = shown;
    gameFrontSaveWindowSettings();
    if (!shown) {
        scnFloatStop(s_scnText.win);
        if (s_popScnPanel[SCN_TEXT_OWNER].open) {
            popOutHide(&s_popScnPanel[SCN_TEXT_OWNER]);
        }
    }
}

/* The Scenario Text window's pop-out choice and its OS window's place, read
   from [WINDOW] (gameFrontScnTextPop*) into s_scnViews[SCN_TEXT_OWNER] the
   first time the window is drawn. gamefront.c has already turned a missing
   or bad row into the defaults (scnTextPopoutLoad). */
static void scnTextPopLoad(void) {
    ScnPanelView &v = s_scnViews[SCN_TEXT_OWNER];
    v.popped = gameFrontScnTextPopped;
    v.popX   = gameFrontScnTextPopX;
    v.popY   = gameFrontScnTextPopY;
    v.popW   = gameFrontScnTextPopW;
    v.popH   = gameFrontScnTextPopH;
    s_scnText.popLoaded = true;
}

/* A line was on screen in the Scenario Text window within the last
   SCN_TEXT_SHOW_SECONDS. Turning the window on in the menu does not count:
   with no line, the window stays fully hidden. */
static bool scnTextRecent(void) {
    return scnTextPrintedRecently(s_scnText.everPrinted, s_scnText.lastPrintMs,
                                  SDL_GetTicks(),
                                  (Uint64)SCN_TEXT_SHOW_SECONDS * 1000u);
}

/* Whether the Scenario Text window's pop-out is to be up: the player chose
   it and pop-outs are available, and the window would be up in the game
   window by the same rule (scnTextWindowShown), so the OS window is up for
   the same time after its last line as the in-game window is. busy is only
   the X's confirm asked from the pop-out: a drag and the settings belong to
   the in-game window. */
static bool scnTextPopOutWanted(bool haveText) {
    if (!s_scnViews[SCN_TEXT_OWNER].popped || !scnPanelPopOutAvailable()) {
        return false;
    }
    const bool shown = gameFrontScnTextShown || !scnPanelCanReopen();
    const bool busy  = s_scnCloseAskOwner == SCN_TEXT_OWNER &&
                       s_scnCloseAskPopout;
    return scnTextWindowShown(shown, scnTextRecent(), haveText, busy);
}

/* Whether the round has a scenario or a mod: a list of scripts, or, from an
   older server that sends no list, the attached scenario's file name. */
static bool scnTextRoundHasScript(ClientSim *cs) {
    if (cs == nullptr) return false;
    if (clientSimGetLobbyScriptCount(cs) > 0) return true;
    const char *file = clientSimGetLobbyScenarioFileName(cs);
    return file != nullptr && file[0] != '\0';
}

/* Draws one row of text at (px, py): the row in near-black one stroke out
   in each of the eight directions, so the letters keep an edge whatever is
   under them, then the row in white. */
static void scnDrawOutlinedRow(ImDrawList *dl, ImFont *font, float height,
                               float px, float py, float o, int alpha,
                               const char *text, const char *textEnd) {
    const ImU32 edge = IM_COL32(0, 0, 0, alpha);
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            dl->AddText(font, height,
                        ImVec2(px + (float)dx * o, py + (float)dy * o),
                        edge, text, textEnd);
        }
    }
    dl->AddText(font, height, ImVec2(px, py),
                IM_COL32(255, 255, 255, alpha), text, textEnd);
}

/* How many rows a text takes: one more than its newlines. */
static int scnTextRowCount(const char *text) {
    int rows = 1;
    for (; *text != '\0'; text++) {
        if (*text == '\n') rows++;
    }
    return rows;
}

/* Draws one line, of one or more rows, from source row `row` down. share is
   the line's centre across, 0 to 1, of the span acrossW units wide whose
   left edge is at the screen point acrossLeft (scnTextAcrossSpan: the text
   area's width). The widest row sets the line's box and its shrink, so
   every row of a line is drawn at one size, and each row is centred in that
   box; a line made smaller to fit across is centred down its rows. Answers
   how many rows the line takes, drawn or not. */
static int scnTextDrawLine(ImDrawList *dl, ImFont *font, const ScnTextFit &fit,
                           float acrossLeft, float acrossW, int row,
                           float share, int alpha, const char *text) {
    if (text == nullptr || text[0] == '\0') return 0;
    const int rows = scnTextRowCount(text);
    if (alpha <= 0 || fit.scale <= 0.0f) return rows;

    float widest = 0.0f;
    for (const char *r = text;;) {
        const char *end = strchr(r, '\n');
        if (end == nullptr) end = r + strlen(r);
        widest = ImMax(widest, font->CalcTextSizeA(SCN_TEXT_LINE_UNITS, FLT_MAX,
                                                   0.0f, r, end).x);
        if (*end == '\0') break;
        r = end + 1;
    }
    const float lineW = widest + 2.0f * SCN_TEXT_OUTLINE_UNITS;
    float x = 0.0f, shrink = 1.0f;
    scnTextLineAcross(acrossW, lineW, share, &x, &shrink);

    const float px     = fit.scale * shrink;   /* pixels per unit, this line */
    const float height = SCN_TEXT_LINE_UNITS * px;
    if (height < 1.0f) return rows;
    const float o = ImMax(SCN_TEXT_OUTLINE_UNITS * px, 1.0f);
    const char *r = text;
    for (int i = 0; i < rows && row + i < SCN_TEXT_MAX_ROWS; i++) {
        const char *end = strchr(r, '\n');
        if (end == nullptr) end = r + strlen(r);
        const float rowW =
            font->CalcTextSizeA(SCN_TEXT_LINE_UNITS, FLT_MAX, 0.0f, r, end).x;
        const float top = scnTextRowTop(row + i) +
                          SCN_TEXT_ROW_UNITS * (1.0f - shrink) * 0.5f;
        scnDrawOutlinedRow(dl, font, height,
                           acrossLeft + x * fit.scale + o +
                               (widest - rowW) * px * 0.5f,
                           fit.originY + top * fit.scale + o, o, alpha, r, end);
        if (*end == '\0') break;
        r = end + 1;
    }
    return rows;
}

/* The rows the round has used so far: the status line's, then the
   announcements'. scnTextSourceHeight counts none as one. */
static int scnTextRowsUsed(void) {
    return s_scnText.statusRows + s_scnText.announceRows;
}

/* Text measured at a row's letter height, in panel units (ScnTextMeasureFn,
   ctx the font). */
static float scnTextMeasure(const char *s, const char *e, void *ctx) {
    return static_cast<ImFont *>(ctx)
        ->CalcTextSizeA(SCN_TEXT_LINE_UNITS, FLT_MAX, 0.0f, s, e)
        .x;
}

/* The lines laid out for an area areaW pixels wide: the source rectangle,
   the rows the status line takes, the largest scale (the letter cap,
   SCN_TEXT_MAX_LETTER_UI_SHARE of the UI text height), and the smallest
   scale the width may give (the letter floor,
   SCN_TEXT_FLOOR_LETTER_UI_SHARE), which only a single word too wide for
   the area at the smallest letter height reaches. */
struct ScnTextArranged {
    float srcW, srcH;
    int   statusRows;
    float maxScale;
    float floorScale;
};

/* Lays the lines out, in place, for an area areaW pixels wide. Each line
   keeps the script's own rows while its widest row fits across areaW at
   the smallest letter height (SCN_TEXT_MIN_LETTER_UI_SHARE); a row that does
   not is broken at its spaces into even rows (scnTextWrapBalanced), and a
   row with no space in a language written without them (Chinese, Japanese,
   Korean) between characters (scnTextBreakUnspaced). A word is never broken
   inside: a row of one word too wide makes the source wider, so the scale
   goes below the smallest letter height, down to the letter floor, and the
   word fits across. The source rectangle is the widest row across,
   and the rows the round has used so far down, or more when the rows here
   are more (scnTextRowsUsed). The letter heights are shares of the UI font
   size in the current ImGui context. */
static ScnTextArranged scnTextArrange(ImFont *font, float areaW, char *status,
                                      size_t statusCap, bool haveStatus,
                                      ScnTextLine *lines, int lineCount) {
    ScnTextArranged a = {};
    const float ui       = ImGui::GetFontSize();
    const float minScale = ui * SCN_TEXT_MIN_LETTER_UI_SHARE /
                           SCN_TEXT_LINE_UNITS;
    a.maxScale = ui * SCN_TEXT_MAX_LETTER_UI_SHARE / SCN_TEXT_LINE_UNITS;
    a.floorScale = ui * SCN_TEXT_FLOOR_LETTER_UI_SHARE / SCN_TEXT_LINE_UNITS;
    const float rowMaxW =
        (areaW > 0.0f && minScale > 0.0f)
            ? areaW / minScale - 2.0f * SCN_TEXT_OUTLINE_UNITS -
                  2.0f * SCN_TEXT_PAD_UNITS
            : 0.0f;
    float widest = 0.0f;
    int   statusRows = 0, announceRows = 0;
    if (haveStatus) {
        if (rowMaxW > 0.0f) {
            scnTextWrapBalanced(status, scnTextMeasure, font, rowMaxW);
            scnTextBreakUnspaced(status, statusCap, scnTextMeasure, font,
                                 rowMaxW);
        }
        statusRows = scnTextRowCount(status);
        widest = ImMax(widest, scnTextContentWidth(status, scnTextMeasure, font));
    }
    for (int i = 0; i < lineCount; i++) {
        if (rowMaxW > 0.0f) {
            scnTextWrapBalanced(lines[i].text, scnTextMeasure, font, rowMaxW);
            scnTextBreakUnspaced(lines[i].text, sizeof(lines[i].text),
                                 scnTextMeasure, font, rowMaxW);
        }
        announceRows += scnTextRowCount(lines[i].text);
        widest = ImMax(widest,
                       scnTextContentWidth(lines[i].text, scnTextMeasure, font));
    }
    a.statusRows = ImMax(s_scnText.statusRows, statusRows);
    a.srcH = scnTextSourceHeight(a.statusRows +
                                 ImMax(s_scnText.announceRows, announceRows));
    a.srcW = (widest > 0.0f) ? widest : SCN_TEXT_SRC_W_UNITS;
    return a;
}

/* The lines, laid out (scnTextArrange) and scaled into the rectangle at
   (x, y) of size w by h: the status line in its rows at the top, then each
   announcement in order, oldest first, in the rows under it. alpha is the
   player's text opacity, 0 to 1, and fades the text and its outline. pre is
   a layout already made for these lines, or null to make one for w. */
static void scnTextDrawLines(ImDrawList *dl, ImFont *font, float x, float y,
                             float w, float h, float alpha, char *status,
                             size_t statusCap, bool haveStatus,
                             ScnTextLine *lines, int lineCount,
                             const ScnTextArranged *pre = nullptr) {
    const ScnTextArranged a =
        pre ? *pre
            : scnTextArrange(font, w, status, statusCap, haveStatus, lines,
                             lineCount);
    const float srcW = a.srcW;
    const ScnTextFit fit = scnTextFitRectHeld(srcW, a.srcH, x, y, w, h,
                                              a.floorScale, a.maxScale);
    /* A line's share across is of the area's width, not of the text
       block's, as the script's position names it. */
    float acrossLeft = fit.originX, acrossW = srcW;
    scnTextAcrossSpan(x, w, fit, srcW, &acrossLeft, &acrossW);
    if (haveStatus) {
        scnTextDrawLine(dl, font, fit, acrossLeft, acrossW, 0, 0.5f,
                        (int)lroundf(255.0f * alpha), status);
    }
    /* Under the status line's rows whether or not it is up this frame, so an
       announcement does not move up when the status line goes. */
    int row = a.statusRows;
    for (int i = 0; i < lineCount; i++) {
        row += scnTextDrawLine(dl, font, fit, acrossLeft, acrossW, row,
                               lines[i].share,
                               (int)lroundf(255.0f * alpha * lines[i].fade),
                               lines[i].text);
    }
}

/* The status line and the announcement, in the Scenario Text window.
   inPopout is false for the game window's pass, which also opens and hides
   the window's pop-out, and true inside the pop-out's own frame
   (renderScenarioTextPopOut), which draws the lines into the OS window. */
static void renderScenarioText(ClientSim *cs, bool inPopout) {
    if (cs == nullptr) {
        s_scnText.menuListed = false;
        if (!inPopout) scnPopOutSync(SCN_TEXT_OWNER, false);
        return;
    }

    const uint32_t now = clientSimGetLastServerTick(cs);

    /* Never white text and a popup at once. While the popup overlay is open
       (a scenario's game.popup or a tutorial message) the status line and
       the announcements are not drawn, and the announcements' clocks stand
       still: a line sent in the same tick as a popup, or while it is open,
       gets its whole time after the popup closes. Called after
       tutorialOverlayRender, so a popup closed this frame lets the lines
       back this frame. The window then has no line, so it goes
       SCN_TEXT_SHOW_SECONDS after the last line showed, and comes back when
       the popup closes and the lines are drawn again.

       The hold is written, and the lines read, under the client mutex: in a
       single-player game the server's thread puts lines into this same
       client sim as it publishes them. */
    uint32_t    statusEndsAt   = SCN_STATUS_NO_COUNTDOWN;
    char        statusWire[PACKET_MAX_CHAT_MESSAGE + 1];
    bool        haveStatusWire = false;
    ScnTextLine lines[SCN_ANNOUNCE_STACK_MAX];
    int         lineCount = 0;
    clientMutexWaitFor();
    clientSimScnAnnounceHold(cs, tutorialOverlayIsOpen(), now);
    if (!clientSimScnAnnounceIsHeld(cs)) {
        const char *sw = clientSimGetScnStatus(cs, &statusEndsAt);
        if (sw != nullptr) {
            SDL_strlcpy(statusWire, sw, sizeof(statusWire));
            haveStatusWire = true;
        }
        /* Every announcement still up, oldest first. A scenario may put a
           second line up while the first is showing; both are drawn, each
           with its own countdown, the newest lowest. Both kinds of line may
           carry the popup's key tokens ({ACCEL}, {QUICK_ROAD} and the rest),
           written out here as the key or control in words; a name is longer
           than its token, so the buffers have room well past the 128 bytes a
           line may be. */
        const int heldCount = clientSimGetScnAnnounceCount(cs);
        for (int i = 0; i < heldCount && lineCount < SCN_ANNOUNCE_STACK_MAX;
             i++) {
            const ClientScnAnnounce *a = clientSimGetScnAnnounceAt(cs, i);
            uint32_t left = 0;
            if (a == nullptr ||
                !scnAnnounceRemaining(a->text, a->arrivedTick, a->ticks, now,
                                      &left)) {
                continue;
            }
            ScnTextLine *l = &lines[lineCount++];
            tutorialExpandTextPlain(a->text, l->text, sizeof(l->text));
            /* Where the script put it, as a share across. The share down is
               not used: every line has rows of its own. */
            l->share = (a->hasPos != 0) ? scnAnnouncePosShare(a->posX) : 0.5f;
            /* Full strength until the last stretch, then out. */
            l->fade  = (left < SCN_ANNOUNCE_FADE_TICKS)
                           ? (float)left / (float)SCN_ANNOUNCE_FADE_TICKS
                           : 1.0f;
        }
    }
    clientMutexRelease();

    ImFont *font = ImGui::GetFont();
    if (font == nullptr) return;

    /* The status line, with its countdown worked out on this client's own
       clock. The rows counted here are the script's own; a line is broken
       into more rows only when it is drawn, by the room it has there
       (scnTextArrange). */
    char statusRaw[SCN_LINE_EXPANDED_MAX];
    char status[SCN_STATUS_LINE_MAX + SCN_LINE_EXPANDED_MAX];
    if (haveStatusWire) {
        tutorialExpandTextPlain(statusWire, statusRaw, sizeof(statusRaw));
    }
    const bool haveStatus =
        scnStatusLineText(haveStatusWire ? statusRaw : nullptr, statusEndsAt,
                          now, status, sizeof(status));
    int announceRows = 0;
    for (int i = 0; i < lineCount; i++) {
        announceRows += scnTextRowCount(lines[i].text);
    }
    const bool haveAnnounce = lineCount > 0;

    /* The rows the round has used so far set the source rectangle's height.
       The script's rows are counted over the round and not frame by frame;
       the width, and the rows that breaking a long line adds, are this
       frame's (scnTextArrange). So the text size follows the widest row on
       screen, and stays the same when a line comes and goes only while the
       letter height cap holds it. */
    if (haveStatus) {
        s_scnText.usedStatus = true;
        s_scnText.statusRows = ImMax(s_scnText.statusRows,
                                     scnTextRowCount(status));
    }
    if (haveAnnounce) {
        s_scnText.usedAnnounce = true;
        s_scnText.announceRows = ImMax(s_scnText.announceRows, announceRows);
    }
    s_scnText.menuListed = scnTextRoundHasScript(cs) ||
                           s_scnText.usedStatus || s_scnText.usedAnnounce;
    /* The window stays up for SCN_TEXT_SHOW_SECONDS after this. */
    if (haveStatus || haveAnnounce) {
        s_scnText.everPrinted = true;
        s_scnText.lastPrintMs = SDL_GetTicks();
    }

    if (!s_scnText.alphaLoaded) {
        s_scnText.bgPct   = scnOpacityClamp(gameFrontScnTextBgAlpha);
        s_scnText.textPct = scnOpacityClamp(gameFrontScnTextTextAlpha);
        /* Never set: no backing (SCN_TEXT_WINDOW_BG_OPACITY_DEFAULT). */
        if (s_scnText.bgPct < 0) {
            s_scnText.bgPct = SCN_TEXT_WINDOW_BG_OPACITY_DEFAULT;
        }
        if (s_scnText.textPct < 0) {
            s_scnText.textPct = SCN_TEXT_OPACITY_DEFAULT;
        }
        s_scnText.alphaLoaded = true;
    }
    if (!s_scnText.popLoaded) scnTextPopLoad();

    /* In the pop-out's own frame: the lines fitted into the whole OS window
       the way the game window fits them (scnTextArrange), on a black
       backing at the player's background opacity, at the player's text
       opacity. With no line it draws nothing. */
    if (inPopout) {
        if (!haveStatus && !haveAnnounce) return;
        const ImVec2 ds  = ImGui::GetIO().DisplaySize;
        ImDrawList  *pdl = ImGui::GetWindowDrawList();
        pdl->AddRectFilled(ImVec2(0.0f, 0.0f), ds,
                           IM_COL32(0, 0, 0, scnBackingAlpha(s_scnText.bgPct)));
        scnTextDrawLines(pdl, font, 0.0f, 0.0f, ds.x, ds.y,
                         (float)s_scnText.textPct / 100.0f, status,
                         sizeof(status), haveStatus, lines, lineCount);
        return;
    }

    /* Popped out: the OS window draws the lines in its own frame, and the
       window here is not drawn, as a popped-out panel's is not
       (renderScenarioPanels). The pop-out is hidden in tablet mode and
       wherever pop-outs are not available, and the window comes back here. */
    SDL_snprintf(s_scnViews[SCN_TEXT_OWNER].name,
                 sizeof(s_scnViews[SCN_TEXT_OWNER].name), "%s",
                 langGetText(STR_SCNTEXT_TITLE));
    if (scnPopOutSync(SCN_TEXT_OWNER,
                      scnTextPopOutWanted(haveStatus || haveAnnounce))) {
        scnFloatStop(s_scnText.win);
        return;
    }

    const float srcW = SCN_TEXT_SRC_W_UNITS;
    const float srcH = scnTextSourceHeight(scnTextRowsUsed());

    /* Tablet mode: no window, the same layout at the top middle of its own
       game view, at the size its zoom gives the text, and left of the
       scenario panel's square when that is shown (scnTextTabletBand). The
       square's window, ##ScenarioSlot, is submitted earlier in the frame by
       the tablet overlay, so Active is this frame's. */
    if (uiModeIsTablet()) {
        scnFloatStop(s_scnText.win);
        if (!haveStatus && !haveAnnounce) return;
        int tvX = 0, tvY = 0, tvW = 0, tvH = 0, tvZoom = 0;
        sdl3DrawGetTabletViewport(&tvX, &tvY, &tvW, &tvH, &tvZoom);
        if (tvW <= 0 || tvH <= 0) return;   /* no view drawn yet */
        const float scale = (float)((tvZoom < 1) ? 1 : tvZoom);
        bool  haveSlot = false;
        float slotX    = 0.0f;
        {
            ImGuiWindow *slot = ImGui::FindWindowByName("##ScenarioSlot");
            if (slot != nullptr && slot->Active && !slot->Hidden &&
                slot->Size.x > 0.0f) {
                haveSlot = true;
                slotX    = slot->Pos.x;
            }
        }
        /* The lines laid out for the room the band has (as
           scnTextTabletBand works it out), and the band at the zoom's scale
           or the letter cap, whichever is smaller. */
        const float tabInset = SCN_PANEL_DEFAULT_INSET * scale;
        float room = (float)tvW;
        if (haveSlot && slotX > (float)tvX && slotX < (float)(tvX + tvW)) {
            room = slotX - tabInset - (float)tvX;
        }
        const ScnTextArranged arr =
            scnTextArrange(font, room, status, sizeof(status), haveStatus,
                           lines, lineCount);
        const ScnTextBand band = scnTextTabletBand(
            (float)tvX, (float)tvY, (float)tvW, arr.srcW, arr.srcH,
            ImMin(scale, arr.maxScale), tabInset, haveSlot, slotX);
        if (band.w <= 0.0f || band.h <= 0.0f) return;
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        if (dl == nullptr) return;
        dl->AddRectFilled(ImVec2(band.x, band.y),
                          ImVec2(band.x + band.w, band.y + band.h),
                          IM_COL32(0, 0, 0,
                                   scnBackingAlpha(SCN_BG_OPACITY_DEFAULT)));
        scnTextDrawLines(dl, font, band.x, band.y, band.w, band.h, 1.0f,
                         status, sizeof(status), haveStatus, lines, lineCount,
                         &arr);
        return;
    }

    /* Up while there is a line to show; for SCN_TEXT_SHOW_SECONDS after a
       line was last on screen, so the player can still grab it; and while
       the player is busy with it, so a drag or the opacity sliders are not
       cut off when a line goes (scnTextWindowShown). */
    const bool haveText = haveStatus || haveAnnounce;
    const bool busy = s_scnText.win.moving || s_scnText.win.resizing ||
                      s_scnText.win.settingsOpen ||
                      s_scnCloseAskOwner == SCN_TEXT_OWNER;
    const bool shown = gameFrontScnTextShown || !scnPanelCanReopen();
    if (!scnTextWindowShown(shown, scnTextRecent(), haveText, busy)) {
        scnFloatStop(s_scnText.win);
        return;
    }

    /* The game's own zoom, as the pixels it comes out at on screen, which
       sets the size the window has before the player resizes it: the text
       at the size the announcement was always drawn at. srcH is for the
       rows the round has used so far, and for one row when it has used
       none (scnTextSourceHeight), so a window with no line has the size it
       will have when the first line comes. */
    int rawZoom = sdl3DrawGetZoomFactor();
    if (rawZoom < 1) rawZoom = 1;
    float gameScale = 1.0f;
    sdl3DrawGetGameRect(nullptr, nullptr, nullptr, nullptr, &gameScale);
    if (gameScale <= 0.0f) gameScale = 1.0f;
    const float scale = (float)rawZoom * gameScale;

    /* The bar sits directly above the text area, so the text area is at
       most the display's height less the tallest the bar can be, and the
       bar stays on screen too. */
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float maxW = ImMax(display.x, SCN_TEXT_MIN_W_PX);
    const float maxH = ImMax(display.y - scnPanelButtonSide(display.y),
                             SCN_TEXT_MIN_H_PX);

    /* In the classic 15 by 15 view the window starts smaller
       (SCN_TEXT_CLASSIC_SHARE). The full screen map owns the window while it
       is up, and has room for the full size. */
    float mx = 0.0f, my = 0.0f, mw = 0.0f, mh = 0.0f;
    const bool overview = sdl3DrawGetOverviewInWindowRect(&mx, &my, &mw, &mh);
    const float defScale = overview ? scale : scale * SCN_TEXT_CLASSIC_SHARE;

    /* The game view, in render pixels, when the full screen map is not up. */
    bool  haveView = false;
    float rx0 = 0.0f, ry0 = 0.0f, rx1 = 0.0f, ry1 = 0.0f;
    if (!overview) {
        float gx, gy, gw, gh, gtw, gth;
        haveView =
            sdl3DrawGetMainViewGameRect(&gx, &gy, &gw, &gh, &gtw, &gth) &&
            sdl3DrawGameToRenderCoords(gx, gy, &rx0, &ry0) &&
            sdl3DrawGameToRenderCoords(gx + gw, gy + gh, &rx1, &ry1);
    }
    const float inset = SCN_PANEL_DEFAULT_INSET * scale;

    /* With no place saved, and a scenario panel at its own default place at
       the left of the game view this frame, the text area fills the room
       from the panel's right edge to the view's right edge, an inset in
       from each, with its top on the panel's top and its bottom on the
       panel's bottom (scnTextBesidePanelPlace). Its width and height are
       that room unless the player has saved a size. The lines are fitted
       into it as into any size (scnTextArrange): as large as the width and
       height allow up to the letter cap, centred both ways. With less room
       than SCN_TEXT_BESIDE_MIN_W_PX, with no panel there, or with the panel
       at a place the player chose, the older default below is used. */
    float besideX = 0.0f, besideY = 0.0f, besideW = 0.0f, besideH = 0.0f;
    const bool beside =
        haveView && s_scnPanelBeside.have &&
        gameFrontScnTextX < 0 && gameFrontScnTextY < 0 &&
        scnTextBesidePanelPlace(s_scnPanelBeside.right, s_scnPanelBeside.top,
                                s_scnPanelBeside.bottom, rx1, display.x,
                                inset, SCN_TEXT_BESIDE_MIN_W_PX,
                                &besideX, &besideY, &besideW, &besideH);

    float w = (gameFrontScnTextW > 0) ? (float)gameFrontScnTextW
            : beside                  ? besideW
                                      : srcW * defScale;
    float h = (gameFrontScnTextH > 0) ? (float)gameFrontScnTextH
            : beside                  ? besideH
                                      : srcH * defScale;
    if (s_scnText.win.resizing) {
        w = s_scnText.win.rawW;
        h = s_scnText.win.rawH;
    }
    w = ImClamp(w, SCN_TEXT_MIN_W_PX, maxW);
    h = ImClamp(h, SCN_TEXT_MIN_H_PX, maxH);

    /* Where it goes when nothing has been saved: beside the default panel
       (see beside above), or else the top middle of the game view, inset
       from the top as the panel is from its corner. The full screen map is
       the view when it owns the window. */
    float defX = (display.x - w) * 0.5f;
    float defY = inset;
    if (beside) {
        defX = besideX;
        defY = besideY;
    } else if (overview) {
        defX = mx + (mw - w) * 0.5f;
        defY = my + inset;
    } else if (haveView) {
        defX = (rx0 + rx1) * 0.5f - w * 0.5f;
        defY = ry0 + inset;
    }

    /* The bar's height, from this frame's w and h only, so it is known
       before the frame begins (scnFloatBegin works it out the same way). */
    const float btn = scnFloatBarHeight(w, h);

    /* x, y, w and h, and the saved gameFrontScnTextX/Y/W/H, are the text
       area's rectangle: the frame's content. A position saved on a larger
       display is brought inside this one, with room above the text area for
       the bar. */
    float wantX = (gameFrontScnTextX >= 0) ? (float)gameFrontScnTextX : defX;
    float wantY = (gameFrontScnTextY >= 0) ? (float)gameFrontScnTextY : defY;
    if (wantX > display.x - w) wantX = display.x - w;
    if (wantY > display.y - h) wantY = display.y - h;
    if (wantX < 0.0f) wantX = 0.0f;
    if (wantY < btn) wantY = btn;

    /* The window frame, the same one a scenario panel has
       (scnFloatBegin): the bar above the text area with the gear and the X,
       the grip in its corner, the edge round it. The differences are
       params: the text area is a rectangle of any shape with no snap
       sizes, at 0% background opacity the edge and the grip show only
       while the pointer is on the window or a drag is on
       (hideFrameAtZeroOpacity). As on the panel, a click or the wheel on
       the text goes through to the game view. */
    ScnFloatFrame f = {};
    f.winId   = "##scenariotext";
    f.owner   = SCN_TEXT_OWNER;
    f.w       = w;
    f.h       = h;
    f.wantX   = wantX;
    f.wantY   = wantY;
    f.minW    = SCN_TEXT_MIN_W_PX;
    f.maxW    = maxW;
    f.minH    = SCN_TEXT_MIN_H_PX;
    f.maxH    = maxH;
    f.square  = false;
    f.snapped = false;
    f.bgPct   = s_scnText.bgPct;
    f.hideFrameAtZeroOpacity = true;
    if (scnFloatBegin(s_scnText.win, f)) {
        /* A resize saves the size in pixels. */
        if (f.resizeDone) {
            const int nw = (int)lroundf(w);
            const int nh = (int)lroundf(h);
            if (nw != gameFrontScnTextW || nh != gameFrontScnTextH) {
                gameFrontScnTextW = nw;
                gameFrontScnTextH = nh;
                gameFrontSaveWindowSettings();
            }
        }

        /* The place is saved, through the debounced window-settings path,
           once the player has moved or resized the window: a window never
           moved keeps following its default place. A resize fixes the
           place as a move does, since it keeps the top-left corner and the
           default place at the top middle moves with the width. With no
           line to show, only a drag saves it (scnTextSavePlace), so a
           window with no line never changes the saved place by itself. */
        const bool everMoved = gameFrontScnTextX >= 0 || gameFrontScnTextY >= 0;
        const bool dragging  = f.moveActive || f.resizeActive;
        if (scnTextSavePlace(dragging, everMoved, haveText) &&
            ((int)f.keepX != gameFrontScnTextX ||
             (int)f.keepY != gameFrontScnTextY)) {
            gameFrontScnTextX = (int)f.keepX;
            gameFrontScnTextY = (int)f.keepY;
            gameFrontSaveWindowSettings();
        }
        if (!dragging && !everMoved) {
            /* Not moved yet: placed again next frame, so it follows the view
               when the main window or the zoom changes. */
            s_scnText.win.placed = false;
        }

        /* The backing, on the text area only, while there is a line. */
        ImDrawList *dl    = ImGui::GetWindowDrawList();
        const ImVec2 text = f.at;
        if (haveText) {
            dl->AddRectFilled(text, ImVec2(text.x + w, text.y + h),
                              IM_COL32(0, 0, 0,
                                       scnBackingAlpha(s_scnText.bgPct)));
        }

        /* The lines, fitted into the text area at the player's text
           opacity. */
        scnTextDrawLines(dl, font, text.x, text.y, w, h,
                         (float)s_scnText.textPct / 100.0f, status,
                         sizeof(status), haveStatus, lines, lineCount);
    }
    scnFloatEnd(s_scnText.win, f);

    char title[128];
    SDL_snprintf(title, sizeof(title), "%s###scntextsettings",
                 langGetText(STR_SCNTEXT_TITLE));
    const int changed = scnFloatSettings(
        s_scnText.win, SCN_TEXT_OWNER, title, f.gearX, f.gearY,
        "scnTextBgAlpha", &s_scnText.bgPct, gameFrontScnTextBgAlpha,
        "scnTextTextAlpha", &s_scnText.textPct, gameFrontScnTextTextAlpha);
    if (changed & SCN_FLOAT_BG_CHANGED) {
        gameFrontScnTextBgAlpha = s_scnText.bgPct;
    }
    if (changed & SCN_FLOAT_TEXT_CHANGED) {
        gameFrontScnTextTextAlpha = s_scnText.textPct;
    }
    if (changed != 0) gameFrontSaveWindowSettings();
}

/* The Scenario Text window's pop-out frame: the lines fitted into the whole
   OS window (renderScenarioText with inPopout true), with the gear and the
   X in its top-right corner, as a panel's pop-out has them
   (scnPopOutButtons). The OS window's own clear colour is under the
   backing. */
static void renderScenarioTextPopOut(ClientSim *cs) {
    PopOutWindow *pw = &s_popScnPanel[SCN_TEXT_OWNER];
    if (!pw->open || !pw->window) return;

    /* Ahead of the ImGui frame: built on this pop-out's renderer. */
    SDL_Texture *gear = scnPopEnsureGear(SCN_TEXT_OWNER, pw->renderer);

    if (!popOutBeginFrame(pw)) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    popOutBeginContent();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    renderScenarioText(cs, true);

    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    scnPopOutButtons(SCN_TEXT_OWNER, ImVec2(0.0f, 0.0f), floorf(ds.x),
                    floorf(ImMin(ds.x, ds.y)), gear);

    popOutEndContent(pw);
    popOutEndFrame(pw);
}

/* About modal + linked markdown popups live in dialogs/imgui_about.cpp so
 * the welcome screen (its own ImGui context) can show the same dialog. */

/* -------------------------------------------------------
 * "Join Game?" confirmation modal — shown when a winbolo://
 * URL is received while already in a game.
 * ------------------------------------------------------- */
static void renderJoinConfirmModal(void) {
    char title[128];
    snprintf(title, sizeof(title), "%s###urlconfirm", langGetText(STR_DLGJOIN_TITLE));
    if (s_showJoinConfirm) {
        ImGui::OpenPopup(title);
        s_showJoinConfirm = false;
    }
    static float s_fadeJoinConfirm = 0.0f;
    bool joinOpen = true;
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(title, &joinOpen,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                            imguiPopupFadeAlpha(&s_fadeJoinConfirm));
        if (s_closeAllPopups) { ImGui::PopStyleVar(); ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
        ImGui::TextUnformatted(langGetText(STR_DLGJOIN_BLURB));
        ImGui::Spacing();
        {
            char joinText[sizeof(s_joinConfirmAddr) + 8];
            formatServerAddressHostPort(s_joinConfirmAddr,
                                        s_joinConfirmPort > 0 ? (unsigned)s_joinConfirmPort : 0u,
                                        joinText, sizeof(joinText));
            ImGui::TextUnformatted(joinText);
        }
        int f = WBUI::DialogFooter(langGetText(STR_CANCEL),
                                   langGetText(STR_DLGJOIN_BUTTON));
        if (f == WBUI::FOOTER_CONFIRM) {
            ImGui::CloseCurrentPopup();
            /* Leave current game and return to menu with the URL queued */
            gameFrontHandleUrlOpen(s_joinConfirmUrl);
            windowNewGame();
        } else if (f == WBUI::FOOTER_CANCEL) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
}

/* -------------------------------------------------------
 * Change Player Name modal (in-game)
 * ------------------------------------------------------- */
static void renderChangeNameModal(ClientSim *cs) {
    char title[128];
    snprintf(title, sizeof(title), "%s###changename", langGetText(STR_DLGCHANGENAME_TITLE));
    if (s_showChangeName) {
        ImGui::OpenPopup(title);
        s_showChangeName    = false;
        s_changeNameBuf[0] = '\0';
        clientSimGetPlayerName(cs, s_changeNameBuf, sizeof(s_changeNameBuf));
    }
    static float s_fadeChangeName = 0.0f;
    bool changeNameOpen = true;
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(title, &changeNameOpen,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                            imguiPopupFadeAlpha(&s_fadeChangeName));
        if (s_closeAllPopups) { ImGui::PopStyleVar(); ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
        ImGui::TextUnformatted(langGetText(STR_DLGSETNAME_BLURB));
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(0);
        ImGui::SetNextItemWidth(dialogFontW(300.0f));
        bool enter = ImGui::InputText("##name", s_changeNameBuf,
                                      sizeof(s_changeNameBuf),
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        int f = WBUI::DialogFooter(langGetText(STR_CANCEL),
                                   langGetText(STR_OK),
                                   /*enterConfirms*/ true);
        bool doOK     = (f == WBUI::FOOTER_CONFIRM) || enter;
        bool doCancel = (f == WBUI::FOOTER_CANCEL);

        if (doOK) {
            s_changeNameBuf[PLAYER_NAME_LAST] = '\0'; /* final byte stays NUL */
            utilStripName(s_changeNameBuf);
            if (s_changeNameBuf[0] == '\0') {
                /* blank — stay open */
            } else if (s_changeNameBuf[0] == '*') {
                /* invalid — stay open */
            } else {
                if (clientSimSetPlayerName(cs, s_changeNameBuf))
                    ImGui::CloseCurrentPopup();
                /* else: name in use — stay open */
            }
        }
        if (doCancel) ImGui::CloseCurrentPopup();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
}

/* -------------------------------------------------------
 * In-game vote widget — one floating window per active vote.
 *
 * Each widget is its own top-level ImGui window (no parent
 * constraint) so the OS window decoration / multi-viewport
 * platform can drag it outside the main game window. We give
 * it a half-transparent background so it doesn't fully obscure
 * the battlefield underneath.
 *
 * Pressing the title-bar X just hides locally; the vote keeps
 * running. Re-press the menu item to bring it back.
 * ------------------------------------------------------- */
/* Per-kind layout state for the vote widget's auto-positioning.
 *
 * Lifecycle:
 *   - active=false initially. When the widget first becomes visible
 *     we set the window to (321*zoom, 0) — flush against the right
 *     edge of the game viewport. After ImGui::Begin we capture the
 *     real size into capturedW/H but mark sizeKnown for next frame.
 *   - On the second frame, with size in hand, we re-position the
 *     window centred in the status-panel column [321, 437], or
 *     below an already-shown sibling vote widget if that centre
 *     would overlap it. Then positioned=true and we stop forcing
 *     SetNextWindowPos so the user can drag the window freely.
 *   - When the widget hides (X-close, auto-dismiss, vote concludes
 *     >5s ago) we clear active=false so the next appearance
 *     re-runs the positioning. */
/* Shared auto-positioning + sizing state for floating panels that
 * pin themselves against the status-panel column. Used by the vote
 * widgets AND the alliance-request modal — anything that wants to
 * sit in the right-of-game column with the same anti-overlap rules. */
struct AutoPanelLayout {
    bool  active;
    bool  sizeKnown;
    bool  positioned;
    float capturedW;
    float capturedH;
    float lastX;
    float lastY;
};
static AutoPanelLayout s_voteLayout[2];
static AutoPanelLayout s_allianceLayout;

/* Source-pixel anchor band for the right-edge column. Status panel
 * starts at x=321 (MAIN_OFFSET_X + MAIN_SCREEN_SIZE_X * TILE_SIZE_X)
 * and ends at x=437. Used as the centering bounds before zoom +
 * gameScale scaling. */
static constexpr float VOTE_ANCHOR_X_LEFT  = 321.0f;
static constexpr float VOTE_ANCHOR_X_RIGHT = 437.0f;
static constexpr float VOTE_ANCHOR_Y_TOP   = 0.0f;

static int voteLayoutIndex(uint8_t kind) {
    if (kind == GAME_VOTE_KIND_BACK_TO_LOBBY) return 0;
    if (kind == GAME_VOTE_KIND_SURRENDER)     return 1;
    return -1;
}

static bool rectsIntersect(float ax, float ay, float aw, float ah,
                            float bx, float by, float bw, float bh) {
    return !(ax + aw <= bx || bx + bw <= ax ||
             ay + ah <= by || by + bh <= ay);
}

/* Compute the on-screen anchor band in actual pixels, accounting for
 * integer-zoom render-target plus the non-integer blit scale used
 * when the window is resized between integer zoom levels.
 *
 *   on-screen X = destX + sourceX * zoomFactor * gameScale
 *
 * sourceX comes from VOTE_ANCHOR_X_* (game-source coords). */
static void autoPanelComputeAnchors(float *anchorXL, float *anchorXR,
                                    float *anchorY) {
    /* The touch layout has no status column to sit over, and the anchors
     * below put the panel on the right gutter's top buttons. There the
     * anchors are the game view's two sides and a little below its top edge,
     * and autoPanelApply puts the panel against the right side. */
    if (uiModeIsTablet()) {
        int vpX = 0, vpY = 0, vpW = 0, vpH = 0, vpZoom = 0;
        sdl3DrawGetTabletViewport(&vpX, &vpY, &vpW, &vpH, &vpZoom);
        if (vpW > 0) {
            if (anchorXL) *anchorXL = (float)vpX;
            if (anchorXR) *anchorXR = (float)(vpX + vpW);
            if (anchorY)  *anchorY  = (float)vpY + ImGui::GetStyle().ItemSpacing.y;
            return;
        }
    }
    /* The full screen map and the 3D view fill the window and have the
     * status column where their own layout puts it, not where the classic
     * screen has it: the classic anchors below put the panel mostly off the
     * window's right side there. */
    if (ImGui::GetFrameCount() - s_fullFrameAnchor.frame <= 1) {
        if (anchorXL) *anchorXL = s_fullFrameAnchor.xl;
        if (anchorXR) *anchorXR = s_fullFrameAnchor.xr;
        if (anchorY)  *anchorY  = s_fullFrameAnchor.y;
        return;
    }
    int rawZoom = sdl3DrawGetZoomFactor();
    if (rawZoom < 1) rawZoom = 1;
    float destX = 0.0f, destY = 0.0f, gameScale = 1.0f;
    sdl3DrawGetGameRect(&destX, &destY, NULL, NULL, &gameScale);
    if (gameScale <= 0.0f) gameScale = 1.0f;
    float effZoom = (float)rawZoom * gameScale;
    if (anchorXL) *anchorXL = destX + VOTE_ANCHOR_X_LEFT  * effZoom;
    if (anchorXR) *anchorXR = destX + VOTE_ANCHOR_X_RIGHT * effZoom;
    if (anchorY)  *anchorY  = destY + VOTE_ANCHOR_Y_TOP   * effZoom;
}

/* Pre-Begin step: set window position, size cap, and background
 * alpha for an auto-positioned panel. siblings (optional) are other
 * already-positioned panels we should stack underneath instead of
 * overlapping. */
static void autoPanelApply(AutoPanelLayout &lay,
                            float anchorXL, float anchorXR, float anchorY,
                            float guessW, float guessH,
                            AutoPanelLayout *const *siblings,
                            int numSiblings,
                            float bgAlpha) {
    float anchorCenter = 0.5f * (anchorXL + anchorXR);
    /* The touch layout's anchors are the game view's two sides, and the
     * panel goes against the right one, a spacing in from the edge, rather
     * than in the middle of the view. */
    bool  rightAlign = uiModeIsTablet();
    float rightEdge  = anchorXR - ImGui::GetStyle().ItemSpacing.x;

    if (!lay.active) {
        /* Stage 1: first frame visible. Pre-guess the size to centre
         * roughly; stage 2 re-centres precisely once Begin gives us
         * the real content size. */
        lay.active = true;
        lay.sizeKnown = false;
        lay.positioned = false;
        float guessX = rightAlign ? rightEdge - guessW
                                  : anchorCenter - guessW * 0.5f;
        for (int j = 0; j < numSiblings; j++) {
            const AutoPanelLayout *other = siblings[j];
            if (!other || !other->active || !other->positioned) continue;
            if (rectsIntersect(guessX, anchorY, guessW, guessH,
                               other->lastX, other->lastY,
                               other->capturedW, other->capturedH)) {
                guessX = other->lastX;
            }
        }
        if (guessX < anchorXL) guessX = anchorXL;
        ImGui::SetNextWindowPos(ImVec2(guessX, anchorY), ImGuiCond_Always);
        lay.lastX = guessX;
        lay.lastY = anchorY;
    } else if (lay.sizeKnown && !lay.positioned && lay.capturedW > 60.0f) {
        /* Stage 2: we now have the real auto-sized width; recentre. */
        float targetX = rightAlign ? rightEdge - lay.capturedW
                                   : anchorCenter - lay.capturedW * 0.5f;
        float targetY = anchorY;
        for (int j = 0; j < numSiblings; j++) {
            const AutoPanelLayout *other = siblings[j];
            if (!other || !other->active || !other->positioned) continue;
            if (rectsIntersect(targetX, targetY, lay.capturedW, lay.capturedH,
                               other->lastX, other->lastY,
                               other->capturedW, other->capturedH)) {
                targetX = other->lastX;
                targetY = other->lastY + other->capturedH;
            }
        }
        if (targetX < anchorXL) targetX = anchorXL;
        ImGui::SetNextWindowPos(ImVec2(targetX, targetY), ImGuiCond_Always);
        lay.lastX = targetX;
        lay.lastY = targetY;
        lay.positioned = true;
    }
    /* Stage 3 (positioned): no SetNextWindowPos — user can drag. */

    /* Width cap: never extend past the WinBolo window's right edge.
     * AutoResize still fits to content; when capped, the height grows
     * downward instead. */
    {
        float windowRight = ImGui::GetIO().DisplaySize.x;
        float maxW = windowRight - lay.lastX;
        if (maxW < 60.0f) maxW = 60.0f;
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(40.0f, 40.0f),
            ImVec2(maxW,  FLT_MAX));
    }

    ImGui::SetNextWindowBgAlpha(bgAlpha);
}

/* Post-Begin step: refresh captured size + on-screen position so
 * stage 2 can centre using the real size and stage 3 can honor user
 * drags. */
static void autoPanelCapture(AutoPanelLayout &lay) {
    ImVec2 wPos  = ImGui::GetWindowPos();
    ImVec2 wSize = ImGui::GetWindowSize();
    lay.capturedW = wSize.x;
    lay.capturedH = wSize.y;
    lay.sizeKnown = true;
    if (lay.positioned) {
        lay.lastX = wPos.x;
        lay.lastY = wPos.y;
    }
}

static void autoPanelReset(AutoPanelLayout &lay) {
    lay.active = false;
    lay.sizeKnown = false;
    lay.positioned = false;
}

/* Controller-mode hint: bound glyph for `action` followed by `text`,
   pointing the player at the Players panel where the action lives. */
static void renderControllerActionHint(const char *action, const char *text) {
    SDL_Texture *glyph = action ? glyphForActionAuto(action) : NULL;
    if (glyph) {
        const float h = ImGui::GetFrameHeight();
        ImGui::Image((ImTextureID)glyph, ImVec2(h, h));
        ImGui::SameLine();
    }
    ImGui::TextWrapped("%s", text);
}

static void renderOneGameVoteWidget(ClientSim *cs, uint8_t kind,
                                    const ClientGameVoteSnapshot *snap) {
    int li = voteLayoutIndex(kind);
    if (li < 0) return;
    AutoPanelLayout &lay = s_voteLayout[li];

    /* Only render while a vote is in-flight or recently concluded
     * and the user hasn't dismissed. */
    if (snap->active == GAME_VOTE_ACTIVE_NONE) { autoPanelReset(lay); return; }
    if (!snap->widgetVisible)                  { autoPanelReset(lay); return; }
    /* Surrender votes are private to the surrendering team — don't render the
     * floating widget for anyone outside that team. */
    if (kind == GAME_VOTE_KIND_SURRENDER && !localCanAnswerGameVote(cs, snap)) {
        autoPanelReset(lay); return;
    }

    /* Auto-dismiss 5 seconds after the vote concludes (pass / fail /
     * cancel). Back-to-lobby with the server's return-to-lobby
     * countdown still active is exempt — keep the widget through the
     * full N → 1 countdown. */
    if (snap->active != GAME_VOTE_ACTIVE_RUNNING && snap->concludedAtMs != 0) {
        bool lobbyCountdownActive =
            (kind == GAME_VOTE_KIND_BACK_TO_LOBBY) &&
            (clientSimGetReturnToLobbySecs(cs) > 0);
        uint32_t age = SDL_GetTicks() - snap->concludedAtMs;
        if (age >= 5000u && !lobbyCountdownActive) {
            clientSimSetGameVoteWidgetVisible(cs, kind, false);
            autoPanelReset(lay);
            return;
        }
    }

    /* Apply the shared auto-panel layout (anti-overlap clamp + width
     * cap + transparency). Siblings: the other vote widget (so they
     * stack instead of overlapping each other). */
    float anchorXL, anchorXR, anchorY;
    autoPanelComputeAnchors(&anchorXL, &anchorXR, &anchorY);
    AutoPanelLayout *siblings[1] = { &s_voteLayout[1 - li] };
    autoPanelApply(lay, anchorXL, anchorXR, anchorY,
                    200.0f, 140.0f, siblings, 1, 0.55f);

    /* Build the title — includes (Draw) tag for ranked manual
     * back-to-lobby votes. The ###id suffix is ImGui's internal
     * window identifier and stays out of the localized portion. */
    char title[128];
    const char *kindName = (kind == GAME_VOTE_KIND_BACK_TO_LOBBY)
                           ? langGetText(STR_VOTE_BACK_TO_LOBBY)
                           : langGetText(STR_VOTE_SURRENDER);
    bool drawTag = (kind == GAME_VOTE_KIND_BACK_TO_LOBBY) &&
                   (snap->triggerSrc == GAME_VOTE_TRIGGER_MANUAL) &&
                   clientSimGetLobbyRanked(cs);
    snprintf(title, sizeof(title), "%s%s###gamevote_%u",
             kindName,
             drawTag ? langGetText(STR_VOTE_DRAW_TAG) : "",
             (unsigned)kind);

    /* ImGui puts a window created with NoBringToFrontOnFocus behind every
     * window there already is. On the touch layout those are the build
     * buttons and the stock bars, which are windows in the right gutter where
     * this widget appears, so it came up underneath them. There it is left
     * to be created in front, and the build buttons' window is the one kept
     * from coming forward when tapped (renderBuildSelectBar). */
    /* No scroll bar: the widget sizes itself to what is in it, so there is
     * never anything to scroll to. On the phone it came out a few units
     * short of its contents and showed a bar down its right side, over the
     * end of the "Passing in" line. */
    ImGuiWindowFlags voteFlags = ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing |
                                 ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse |
                                 ImGuiWindowFlags_NoNavInputs;
    if (!uiModeIsTablet()) voteFlags |= ImGuiWindowFlags_NoBringToFrontOnFocus;

    bool open = true;
    if (!ImGui::Begin(title, &open, voteFlags)) {
        ImGui::End();
        if (!open) { clientSimSetGameVoteWidgetVisible(cs, kind, false); autoPanelReset(lay); }
        return;
    }

    autoPanelCapture(lay);

    /* Tally + circular progress.
     *
     * Ring is split into one slice per eligible voter:
     *   - green  : voted yes
     *   - red    : voted no
     *   - gray   : not yet voted (background)
     *
     * When eligibleCount is unknown (legacy server / not running) we
     * fall back to a single yes-vs-threshold green arc on a gray
     * background, matching the pre-noCount behavior. */
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 base = ImGui::GetCursorScreenPos();
    /* 22 beside the desktop's text. The touch layout's text is several times
     * that size, so there the ring is sized from the font, to stand as tall
     * as the two lines beside it, and its strokes and margins grow with it. */
    float radius = uiModeIsTablet() ? ImGui::GetFontSize() * 1.1f : 22.0f;
    float ringK  = radius / 22.0f;
    ImVec2 centre(base.x + radius + 2.0f * ringK, base.y + radius + 2.0f * ringK);

    /* Background ring (drawn always; the colored arcs paint over it). */
    dl->AddCircle(centre, radius, IM_COL32(120, 120, 120, 200), 36, 3.0f * ringK);

    const ImU32 kYes  = IM_COL32(80, 200, 80, 255);
    const ImU32 kNo   = IM_COL32(220, 70, 70, 255);
    const float kStart = -IM_PI * 0.5f;   /* 12 o'clock */

    if (snap->eligibleCount > 0) {
        float slice = (2.0f * IM_PI) / (float)snap->eligibleCount;
        if (snap->yesCount > 0) {
            float a0 = kStart;
            float a1 = a0 + slice * (float)snap->yesCount;
            dl->PathArcTo(centre, radius, a0, a1, 36);
            dl->PathStroke(kYes, 0, 3.5f * ringK);
        }
        if (snap->noCount > 0) {
            float a0 = kStart + slice * (float)snap->yesCount;
            float a1 = a0 + slice * (float)snap->noCount;
            dl->PathArcTo(centre, radius, a0, a1, 36);
            dl->PathStroke(kNo, 0, 3.5f * ringK);
        }
    } else if (snap->threshold > 0 && snap->yesCount > 0) {
        float progress = (float)snap->yesCount / (float)snap->threshold;
        if (progress > 1.0f) progress = 1.0f;
        float a0 = kStart;
        float a1 = a0 + progress * IM_PI * 2.0f;
        dl->PathArcTo(centre, radius, a0, a1, 36);
        dl->PathStroke(kYes, 0, 3.5f * ringK);
    }

    /* Reserve the space for the ring + put the tally text next to it. */
    ImGui::Dummy(ImVec2(radius * 2 + 8 * ringK, radius * 2 + 4 * ringK));
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::Text("%u / %u",
                (unsigned)snap->yesCount, (unsigned)snap->threshold);
    if (snap->active == GAME_VOTE_ACTIVE_RUNNING) {
        /* Solo (single eligible voter) "are you sure?" grace: server
         * gives one-human votes 5 s after the yes before firing, so
         * a misclick is reversible. Multi-human votes fire instantly
         * on unanimity, so this branch only ever shows for solo. */
        bool soloPendingPass = (snap->threshold == 1 &&
                                snap->yesCount >= snap->threshold);
        if (soloPendingPass) {
            ImGui::TextColored(ImVec4(0.0f, 0.85f, 0.0f, 1.0f),
                               "Passing in %us...",
                               (unsigned)snap->secondsRemaining);
        } else if (snap->eligibleCount > 1) {
            /* Only show the countdown deadline when there's more than one
             * voter — for a solo vote it's meaningless since the
             * single voter decides instantly on yes. */
            ImGui::TextDisabled("%us left", (unsigned)snap->secondsRemaining);
        }
    } else if (snap->active == GAME_VOTE_ACTIVE_PASSED) {
        /* For back-to-lobby: show "Return to lobby in N" while the
         * server's snapshot-driven countdown is still running, then
         * fall back to plain "Passed" once it's expired (or for
         * surrender, which doesn't drive the countdown itself). */
        uint8_t rtlSecs = clientSimGetReturnToLobbySecs(cs);
        if (kind == GAME_VOTE_KIND_BACK_TO_LOBBY && rtlSecs > 0) {
            /* Wrap so the line fits when the widget is width-capped
             * against a narrow status column (e.g. at 1x zoom). */
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  ImVec4(0.0f, 0.9f, 0.0f, 1.0f));
            ImGui::TextWrapped("Return to lobby in %u", (unsigned)rtlSecs);
            ImGui::PopStyleColor();
        } else {
            ImGui::TextColored(ImVec4(0.0f, 0.9f, 0.0f, 1.0f), "Passed");
        }
    } else if (snap->active == GAME_VOTE_ACTIVE_FAILED) {
        ImGui::TextColored(ImVec4(0.9f, 0.4f, 0.2f, 1.0f), "Failed");
    } else if (snap->active == GAME_VOTE_ACTIVE_CANCELLED) {
        ImGui::TextDisabled("Cancelled");
    }
    ImGui::EndGroup();

    /* Yes / No buttons — only meaningful while the vote is running.
     * Highlight the user's current choice so they can see their stance. */
    if (snap->active == GAME_VOTE_ACTIVE_RUNNING &&
        localCanAnswerGameVote(cs, snap)) {
        ImGui::Spacing();
        if (uiShouldUseControllerMode()) {
            renderControllerActionHint(SI_ACTION_VIEW_PLAYERS,
                                       langGetText(STR_VOTE_RESPOND_IN_PLAYERS));
        } else {
            BYTE me = clientSimGetMyPlayerNum(cs);
            bool myYes = (me < 16) && ((snap->votes >> me) & 1u);

            if (myYes) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.6f, 0.0f, 1.0f));
            if (ImGui::Button(langGetText(STR_YES), ImVec2(dialogFontW(80.0f), 0))) {
                clientSimNetSendGameVoteToggle(cs, kind, GAME_VOTE_TOGGLE_YES);
            }
            if (myYes) ImGui::PopStyleColor();

            ImGui::SameLine();
            if (ImGui::Button(langGetText(STR_NO), ImVec2(dialogFontW(80.0f), 0))) {
                clientSimNetSendGameVoteToggle(cs, kind, GAME_VOTE_TOGGLE_NO);
            }
        }
    }

    ImGui::End();
    if (!open) {
        clientSimSetGameVoteWidgetVisible(cs, kind, false);
        autoPanelReset(lay);
    }
}

static void renderGameVoteWidgets(ClientSim *cs) {
    if (!cs) return;
    if (clientSimGetNetStatus(cs) != netRunning) return;
    static const uint8_t kinds[] = {
        GAME_VOTE_KIND_BACK_TO_LOBBY, GAME_VOTE_KIND_SURRENDER
    };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        ClientGameVoteSnapshot snap = {};
        if (!clientSimGetGameVote(cs, kinds[i], &snap)) continue;
        renderOneGameVoteWidget(cs, kinds[i], &snap);
    }
}

/* -------------------------------------------------------
 * Alliance Request modal
 * ------------------------------------------------------- */
static void renderAllianceRequest(ClientSim *cs) {
    if (s_showAllianceOpen) {
        s_allianceVisible = true;
        s_showAllianceOpen = false;
    }
    if (!s_allianceVisible) { autoPanelReset(s_allianceLayout); return; }

    /* Use the same auto-positioning + width cap + transparency as
     * the vote widgets. Siblings: both vote widgets so the alliance
     * request stacks below any active vote. */
    float anchorXL, anchorXR, anchorY;
    autoPanelComputeAnchors(&anchorXL, &anchorXR, &anchorY);
    AutoPanelLayout *siblings[2] = { &s_voteLayout[0], &s_voteLayout[1] };
    autoPanelApply(s_allianceLayout, anchorXL, anchorXR, anchorY,
                    220.0f, 100.0f, siblings, 2, 0.55f);

    char title[128];
    snprintf(title, sizeof(title), "%s###alliancereq", langGetText(STR_DLGALLIANCE_TITLE));
    if (ImGui::Begin(title, &s_allianceVisible,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoNavInputs)) {
        autoPanelCapture(s_allianceLayout);
        {
            MessageArgs args = {};
            strncpy(args.playerName, s_alliancePlayerName, sizeof(args.playerName) - 1);
            args.playerFlags = clientSimGetPlayerAccountFlags(cs, s_alliancePlayerNum);
            clientSimGetPlayerCountryCode(cs, s_alliancePlayerNum, args.playerCountry);
            ImGui::TextWrapped("%s", langGetTextFmt(STR_DLGALLIANCE_BLURB, &args));
        }
        ImGui::Spacing();
        if (uiShouldUseControllerMode()) {
            renderControllerActionHint(SI_ACTION_VIEW_PLAYERS,
                                       langGetText(STR_ALLIANCE_RESPOND_IN_PLAYERS));
        } else {
            if (ImGui::Button(langGetText(STR_DLGALLIANCE_ACCEPT), ImVec2(dialogFontW(80.0f), 0))) {
                clientSimAllianceAccept(cs, s_alliancePlayerNum);
                s_allianceVisible = false;
            }
            imguiHandOnHover();
            ImGui::SameLine();
            if (ImGui::Button(langGetText(STR_DLGALLIANCE_DECLINE), ImVec2(dialogFontW(80.0f), 0))) {
                s_allianceVisible = false;
            }
            imguiHandOnHover();
        }
    }
    ImGui::End();
    if (!s_allianceVisible) autoPanelReset(s_allianceLayout);
}

/* -------------------------------------------------------
 * Gamepad binding helpers — orphaned from their original host
 * popup (renderKeySetupModal, removed when main moved the in-game
 * Key Setup popup to imgui_keysetup.cpp:imguiKeySetupRenderInGamePopup).
 * Kept here so a follow-up commit can hook them into the new popup
 * to restore controller rebinding UI.  The keyboard-side scaffolding
 * (keySetupRow, keySetupFieldPtr, keySetupScancodeLabel) is gone with
 * the popup; its replacement lives in imgui_keysetup.cpp.
 * ------------------------------------------------------- */

/* Returns a stable short label for the binding's button/axis using
 * SDL_GetGamepadStringForButton/Axis.  Used for both the procedural
 * keycap fallback text and the default row label when no PNG art
 * exists in the active glyph set. */
static const char *gamepadBindingLabel(const GamepadBinding *b) {
    if (!b) return "-";
    if (b->kind == GP_BIND_NONE) return "-";
    if (b->kind == GP_BIND_BUTTON) {
        const char *n = SDL_GetGamepadStringForButton((SDL_GamepadButton)b->code);
        return (n && n[0]) ? n : "?";
    }
    if (b->kind == GP_BIND_TRIGGER) {
        const char *n = SDL_GetGamepadStringForAxis((SDL_GamepadAxis)b->code);
        return (n && n[0]) ? n : "?";
    }
    return "?";
}

/* Snapshot trigger state — a trigger that's already pulled at the
   moment of a Change-click must release before a re-press counts as
   the player's choice.  Shared by both slot-Change buttons. */
static void armTriggersForCapture(void) {
    SDL_Gamepad *gp = inputGamepadGetActiveHandle();
    for (int t = 0; t < 2; ++t) {
        SDL_GamepadAxis ax = (t == 0) ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER
                                      : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
        float v = gp ? (float)SDL_GetGamepadAxis(gp, ax) * (1.0f / 32767.0f) : 0.0f;
        s_keySetupTrigArmed[t] = (v <= 0.5f);
    }
}

/* Renders one slot's glyph + label, or a faded "—" placeholder when
   the binding is NONE.  Used by gamepadSetupRow for both pri and sec. */
static void gamepadSetupRenderSlot(const GamepadBinding *b) {
    float textLineH = ImGui::GetTextLineHeight();
    float glyphSize = textLineH * 1.5f;
    float glyphYOff = (glyphSize - textLineH) * 0.5f;
    float cursorY   = ImGui::GetCursorPosY();

    if (!b || b->kind == GP_BIND_NONE) {
        /* Faded em-dash placeholder; reserves the same vertical room
           as a real glyph so rows keep aligning. */
        ImGui::SetCursorPosY(cursorY - glyphYOff);
        ImGui::Dummy(ImVec2(glyphSize, glyphSize));
        ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::SetCursorPosY(cursorY);
        ImGui::TextDisabled("%s", "-");
        return;
    }

    const char  *name  = gamepadBindingLabel(b);
    SDL_Texture *glyph = NULL;
    if (b->kind == GP_BIND_BUTTON) {
        glyph = glyphForGamepadButton((SDL_GamepadButton)b->code);
    } else if (b->kind == GP_BIND_TRIGGER) {
        glyph = glyphForGamepadAxis((SDL_GamepadAxis)b->code);
    }
    ImGui::SetCursorPosY(cursorY - glyphYOff);
    if (glyph) {
        ImGui::Image((ImTextureID)glyph, ImVec2(glyphSize, glyphSize));
    } else {
        drawProceduralKeycapAt(ImGui::GetCursorScreenPos(), glyphSize, name);
        ImGui::Dummy(ImVec2(glyphSize, glyphSize));
    }
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::SetCursorPosY(cursorY);
    ImGui::TextUnformatted(name);
}

/* Render a single gamepad-binding row with both slots:
   "Label  [pri glyph][pri text]  [sec glyph][sec text]  [Change Pri][Change Sec]" */
static void gamepadSetupRow(const char *label, GamepadAction action) {
    const GamepadBinding *bp = &s_keySetupGamepadBindings.b[(int)action].pri;
    const GamepadBinding *bs = &s_keySetupGamepadBindings.b[(int)action].sec;
    bool waitingPri = (s_keySetupGamepadWaitingAction == (int)action &&
                       s_keySetupGamepadWaitingSlot   == GP_SLOT_PRIMARY);
    bool waitingSec = (s_keySetupGamepadWaitingAction == (int)action &&
                       s_keySetupGamepadWaitingSlot   == GP_SLOT_SECONDARY);

    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(label);

    /* Column 1: both slot glyphs side by side, separated by a tab-wide
       gap.  When a slot is waiting for capture, its half shows the
       prompt instead. */
    ImGui::TableSetColumnIndex(1);
    if (waitingPri) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "%s",
                           langGetText(STR_GP_REBIND_PROMPT));
    } else {
        gamepadSetupRenderSlot(bp);
    }
    ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 2.0f);
    if (waitingSec) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "%s",
                           langGetText(STR_GP_REBIND_PROMPT));
    } else {
        gamepadSetupRenderSlot(bs);
    }

    /* Column 2: two stacked SmallButtons (Change Pri / Change Sec).
       While one slot is being captured, its button reads "Cancel"
       and the other slot's button stays enabled but inert via PushID
       isolation. */
    ImGui::TableSetColumnIndex(2);
    ImGui::PushID(0x1000 + (int)action);
    if (waitingPri) {
        if (ImGui::SmallButton(langGetText(STR_CANCEL))) {
            s_keySetupGamepadWaitingAction = (int)GP_ACT_COUNT;
        }
    } else {
        if (ImGui::SmallButton(langGetText(STR_DLGKEYSETUP_CHANGE))) {
            s_keySetupGamepadWaitingAction = (int)action;
            s_keySetupGamepadWaitingSlot   = GP_SLOT_PRIMARY;
            armTriggersForCapture();
        }
    }
    ImGui::PushID(1);
    if (waitingSec) {
        if (ImGui::SmallButton(langGetText(STR_CANCEL))) {
            s_keySetupGamepadWaitingAction = (int)GP_ACT_COUNT;
        }
    } else {
        if (ImGui::SmallButton(langGetText(STR_DLGKEYSETUP_CHANGE))) {
            s_keySetupGamepadWaitingAction = (int)action;
            s_keySetupGamepadWaitingSlot   = GP_SLOT_SECONDARY;
            armTriggersForCapture();
        }
    }
    ImGui::PopID();
    ImGui::PopID();
}

/* -------------------------------------------------------
 * The player's own pause of a single player game.
 * ------------------------------------------------------- */

/* Whether the player may pause this game themselves: a single player game
   that is under way, in which they have a tank. Not in the lobby or its
   countdown, not while the game's start delay is counting down, and not
   once the game is over. */
static bool userPauseAllowed(ClientSim *cs) {
    return cs != nullptr && clientSimIsSinglePlayer(cs) &&
           clientSimIsRunning(cs) && !clientSimIsSpectator(cs) &&
           clientSimGetNetStatus(cs) == netRunning &&
           clientSimGetGmeStartDelay(cs) == 0;
}

extern "C" bool sdl3ImguiUserPauseAllowed(struct ClientSim *cs) {
    return userPauseAllowed(cs);
}

/* Whether the player's own pause is on. */
static bool userGamePaused(void) {
    return clientFrontPauseIsOn(CLIENT_FRONT_PAUSE_USER);
}

/* Pause the game, or resume it if the player's pause is on. Does nothing
   where the player may not pause. */
static void toggleUserPause(ClientSim *cs) {
    if (!userPauseAllowed(cs)) return;
    windowUserPause(cs, !userGamePaused());
}

/* The pause control for this frame: the single player pause, or in a network
   game the server's player pause where the server allows it. The pause key,
   the Pause Game shortcut, both menu bars' Pause Game item and the note's
   Resume button all read this and act through pauseControlAct, so they show
   and do the same thing. */
static ClientPauseControl pauseControlNow(ClientSim *cs) {
    return clientFrontPauseControl(cs, SDL_GetTicks(), userPauseAllowed(cs),
                                   userGamePaused());
}

/* Do what the control says, where it is enabled. The action is chosen from
   the pause state this client holds, which changes only when the server's
   CTRL_PAUSE_STATE arrives: a second press before then sends the same
   request again, which the server refuses, never the opposite one. */
static void pauseControlAct(ClientSim *cs, const ClientPauseControl &c) {
    if (c.state != CLIENT_PAUSE_CONTROL_ENABLED) return;
    if (!c.network) {
        toggleUserPause(cs);
        return;
    }
    clientSimNetSendPlayerPause(cs, !c.resume);
}

/* The Pause Game item's text, without an ImGui id, for the in-window menu and
   the macOS menu bar alike. In a network game it carries this player's pauses
   left while it can pause, or the seconds until it can be used during the
   cooldown and before another player's pause may be resumed. */
static void pauseControlLabel(const ClientPauseControl &c, char *buf, size_t cap) {
    MessageArgs args = {};
    if (c.network && c.state == CLIENT_PAUSE_CONTROL_ENABLED && !c.resume) {
        args.number = (int)c.pausesLeft;
        SDL_strlcpy(buf, langGetTextFmt(STR_MENU_PAUSE_GAME_LEFT, &args), cap);
    } else if (c.network && c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.waitSec > 0) {
        args.number = (int)c.waitSec;
        SDL_strlcpy(buf, langGetTextFmt(c.resume ? STR_MENU_RESUME_GAME_IN
                                                 : STR_MENU_PAUSE_GAME_IN, &args), cap);
    } else {
        SDL_strlcpy(buf, langGetText(c.resume ? STR_MENU_RESUME_GAME : STR_MENU_PAUSE_GAME), cap);
    }
}

/* Where the Paused note goes: the point its top middle is placed on, centred
   at the top of the main viewport's work area, which starts below the
   in-window menu bar where there is one. The same in every layout. The one
   place the note's position is decided. */
static ImVec2 pauseNotePos(void) {
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    return ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                  vp->WorkPos.y + ImGui::GetStyle().ItemSpacing.y);
}

/* The lines of the note for a player's pause of a network game, drawn into
   the note's window: "Game paused by NAME", the time left (or, once the
   pause has ended, the countdown before play starts again), "NAME has N
   pauses left", the AI players' line when the bots are paused too, then the
   Resume button. The button is left out in the countdown and where the
   player has no pause control (a spectator); it is greyed, with the seconds
   to wait, until this player may resume. When the server console's pause is
   on as well, the event names the console and not the pauser, so the first
   line is the plain "Game paused", there is no pauses left line, and the
   countdown is not shown: the console's pause holds the game after it.
   Returns false, having drawn nothing, when no player's pause is on, and the
   caller draws the server's pause lines as before. */
static bool renderPlayerPauseNote(ClientSim *cs, uint8_t flags,
                                  const ImVec4 &colour) {
    if ((flags & SIM_PAUSE_FLAG_GAME) == 0) return false;
    const uint64_t now      = SDL_GetTicks();
    const bool playerReason = clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_PLAYER;
    const uint32_t secLeft  = clientSimGetServerPauseSecondsLeft(cs, now);
    const uint32_t countdown = clientSimGetServerPauseCountdown(cs, now);
    if (!playerReason && secLeft == 0) return false;

    const uint8_t who = clientSimGetServerPauseWho(cs);
    const char *name  = (playerReason && who < MAX_TANKS)
                            ? sdl3ImguiGetPlayerName((unsigned char)who) : "";
    const bool named  = name != nullptr && name[0] != '\0';
    MessageArgs args = {};
    if (named) SDL_strlcpy(args.playerName, name, sizeof(args.playerName));

    if (named) {
        ImGui::TextColored(colour, "%s", langGetTextFmt(STR_PAUSE_NOTE_BY, &args));
    } else {
        ImGui::TextColored(colour, "%s", langGetText(STR_PAUSE_NOTE_GAME));
    }
    const bool counting = playerReason && countdown > 0;
    if (counting) {
        args.number = (int)countdown;
        ImGui::TextColored(colour, "%s", langGetTextFmt(STR_PAUSE_NOTE_COUNTDOWN, &args));
    } else {
        SDL_snprintf(args.string1, sizeof(args.string1), "%u:%02u",
                     (unsigned)(secLeft / 60u), (unsigned)(secLeft % 60u));
        ImGui::TextColored(colour, "%s", langGetTextFmt(STR_PAUSE_NOTE_TIME_LEFT, &args));
    }
    if (named) {
        const uint8_t left = clientSimGetPausesLeftOf(cs, who);
        args.number = (int)left;
        ImGui::TextColored(colour, "%s",
                           langGetTextFmt(left == 1 ? STR_PAUSE_NOTE_PAUSES_LEFT_ONE
                                                    : STR_PAUSE_NOTE_PAUSES_LEFT, &args));
    }
    if ((flags & SIM_PAUSE_FLAG_BOTS) != 0) {
        ImGui::TextColored(colour, "%s", langGetText(STR_PAUSE_NOTE_AI));
    }

    if (counting) return true;
    const ClientPauseControl pc = pauseControlNow(cs);
    if (pc.state == CLIENT_PAUSE_CONTROL_HIDDEN) return true;
    const bool canPress = pc.state == CLIENT_PAUSE_CONTROL_ENABLED && pc.resume;
    char label[96];
    if (pc.state == CLIENT_PAUSE_CONTROL_DISABLED && pc.waitSec > 0) {
        MessageArgs waitArgs = {};
        waitArgs.number = (int)pc.waitSec;
        SDL_strlcpy(label, langGetTextFmt(STR_PAUSE_RESUME_IN, &waitArgs), sizeof(label));
    } else {
        SDL_strlcpy(label, langGetText(STR_PAUSE_RESUME), sizeof(label));
    }
    /* At least the single player button's width, and wider when the label
       carries the seconds to wait; the id stays the same while the text
       changes. */
    const float textW = ImGui::CalcTextSize(label).x +
                        ImGui::GetStyle().FramePadding.x * 2.0f;
    const float minW  = dialogFontW(80.0f);
    SDL_strlcat(label, "###pauseresume", sizeof(label));
    ImGui::BeginDisabled(!canPress);
    if (ImGui::Button(label, ImVec2(textW > minW ? textW : minW, 0))) {
        pauseControlAct(cs, pc);
    }
    ImGui::EndDisabled();
    if (canPress) imguiHandOnHover();
    return true;
}

/* The note shown while the player's own pause is on, with a button that
   resumes the game. Not shown for the other reasons a single player game is
   paused: each of those has its own window already.

   While the player's own pause is off and a game is running, the same note
   shows the server's pause instead (CTRL_PAUSE_STATE), with no button: one
   line for the game pause, then one for the AI pause, for each that is on
   (langPauseNoteLines in lang.h chooses them; the game line reads "Waiting
   for a player" while the server waits for a human player to join). The
   player cannot end a server's pause from here. A player's pause of a
   network game has its own lines and a Resume button instead
   (renderPlayerPauseNote).

   NoFocusOnAppearing and NoNav keep it from taking the keyboard: it is not
   focused when it appears, and clicking it cannot make it the nav window, so
   io.WantCaptureKeyboard stays false and the pause key and the Pause Game
   shortcut still reach the game. It is put in front of every other window
   each frame, the scenario windows among them, so it is not hidden under one
   placed at the top of the view; not while a popup is open, which has to
   stay in front of it. */
static void renderPauseNote(ClientSim *cs) {
    const bool own = userGamePaused();
    uint8_t serverFlags = 0;
    if (!own && cs != nullptr && clientSimIsRunning(cs)) {
        serverFlags = clientSimGetServerPauseFlags(cs);
    }
    if (!own && serverFlags == 0) return;

    ImGui::SetNextWindowPos(pauseNotePos(), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##pausenote", nullptr, flags)) {
        if (ImGui::GetCurrentContext()->OpenPopupStack.Size == 0) {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        }
        const ImVec4 noteColour(1.0f, 0.9f, 0.47f, 1.0f);
        if (own) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(noteColour, "%s", langGetText(STR_PAUSE_NOTE));
            ImGui::SameLine();
            if (ImGui::Button(langGetText(STR_PAUSE_RESUME),
                              ImVec2(dialogFontW(80.0f), 0))) {
                toggleUserPause(cs);
            }
            imguiHandOnHover();
        } else if (!renderPlayerPauseNote(cs, serverFlags, noteColour)) {
            langid lines[2];
            const int n = langPauseNoteLines(
                serverFlags, clientSimGetServerPauseReason(cs), lines);
            for (int i = 0; i < n; i++) {
                ImGui::TextColored(noteColour, "%s", langGetText(lines[i]));
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

/* -------------------------------------------------------
 * Settings panel — collects Edit + WinBolo menu options
 * into a single window for in-game use and mobile.
 * ------------------------------------------------------- */
static void renderSettingsPanel(ClientSim *cs) {
    if (!s_showSettings) return;

    if (uiModeIsTablet()) {
        ImGuiIO &io = ImGui::GetIO();
        float w = io.DisplaySize.x * 0.8f;
        float h = io.DisplaySize.y * 0.8f;
        ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    } else {
        /* Scale the panel with the UI scale — the font and style sizes are
           bumped on Deck (1.5x) and high-DPI desktop, so a fixed 520px window
           clips the wider translated labels and combos.  It opens 80% of the
           screen wide, between 680px and 900px, as the pre-game panel does,
           so the tab names fit. */
        ImGui::SetNextWindowSize(
            ImVec2(SDL_clamp(ImGui::GetIO().DisplaySize.x * 0.8f,
                             680 * s_uiScale, 900 * s_uiScale),
                   580 * s_uiScale),
            ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(ImVec2(280 * s_uiScale, 200 * s_uiScale),
                                            ImVec2(FLT_MAX, FLT_MAX));
    }
    bool *pOpen = uiModeIsTablet() ? nullptr : &s_showSettings;
    ImGuiWindowFlags flags = uiModeIsTablet() ? (ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse) : 0;
    if (s_settingsRaise) {
        /* The Settings key with the panel already up: bring it forward. */
        s_settingsRaise = false;
        ImGui::SetNextWindowCollapsed(false);
        ImGui::SetNextWindowFocus();
    }
    char title[128];
    snprintf(title, sizeof(title), "%s###settings", langGetText(STR_DLGSETTINGS_TITLE));
    if (!ImGui::Begin(title, pOpen, flags)) {
        ImGui::End();
        return;
    }

    SettingsRenderCtx ctx = {};
    ctx.cs = cs;
    ctx.inGame = true;
    ctx.pendingZoom = 255;
    ctx.pendingFullScreen = -1;

    /* Controller tab cycling: shoulder buttons (or the Steam menu-tab actions
       where the pad is hidden from SDL) step through the tabs, wrapping at the
       ends.  Every in-game tab is present except Hosting in the web build,
       where a browser tab can't listen for connections, Steam Workshop
       anywhere Steam's Workshop is not running, and 3D where there is no 3D
       view. */
    enum { STAB_GENERAL, STAB_DISPLAY, STAB_SKIN, STAB_3D, STAB_SOUND, STAB_CONTROLS, STAB_GAMEHUD, STAB_HOSTING, STAB_WORKSHOP, STAB_LAST, STAB_COUNT };
    static int s_igActiveTab = STAB_GENERAL;
    static int s_igForceTab  = -1;
#if defined(WINBOLO_SCENE3D)
    /* Asked for on its 3D tab (sdl3ImguiOpenSettings3dTab). */
    if (s_settingsWant3dTab) {
        s_settingsWant3dTab = false;
        s_igForceTab = STAB_3D;
    }
#endif
    bool present[STAB_COUNT];
    present[STAB_GENERAL]  = true;
    present[STAB_DISPLAY]  = true;
    present[STAB_SKIN]     = true;
    /* The 3D view's settings, wherever the 3D view is built; the touch layout
       has no 3D view to set. */
#if IMGUI_SETTINGS_3D_TAB
    present[STAB_3D]       = !uiModeIsTablet();
#else
    present[STAB_3D]       = false;
#endif
    present[STAB_SOUND]    = true;
    present[STAB_CONTROLS] = true;
    present[STAB_GAMEHUD]  = true;
#if defined(__EMSCRIPTEN__)
    present[STAB_HOSTING]  = false;
#else
    present[STAB_HOSTING]  = true;
#endif
    /* The Workshop's module is desktop only, and the tab needs Steam. */
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    present[STAB_WORKSHOP] = steam_workshop_available();
#else
    present[STAB_WORKSHOP] = false;
#endif
    present[STAB_LAST]     = true;
    {
        int shift = (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) ? 1 : 0)
                  - (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) ? 1 : 0);
        if (shift == 0) shift = imguiSteamNavConsumeMenuTabShift();
        if (shift != 0) {
            int i = s_igActiveTab;
            do { i = (i + shift + STAB_COUNT) % STAB_COUNT; } while (!present[i] && i != s_igActiveTab);
            s_igForceTab = i;
        }
    }

    /* With ten tabs the bar is wider than a 1280-wide window: it scrolls,
       so every name is shown whole, and the chosen tab is brought into
       view. */
    if (ImGui::BeginTabBar("##settingsTabs",
                           ImGuiTabBarFlags_FittingPolicyScroll)) {
        if (ImGui::BeginTabItem(langGetText(STR_DLGLOBBY_CHAT_GENERAL), nullptr,
                s_igForceTab == STAB_GENERAL ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_GENERAL;
            ImGui::BeginChild("##generalPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRenderGeneralTab(&ctx);
            /* Scan the installed languages once and cache for the process
               lifetime — they don't change at runtime, so the entries are
               intentionally never freed. */
            static LangFileEntry *s_langEntries = nullptr;
            static int            s_langCount   = 0;
            static bool           s_langScanned = false;
            if (!s_langScanned) {
                s_langEntries = langPickerScan(&s_langCount);
                s_langScanned = true;
            }
            imguiSettingsRenderLanguagePicker(s_langEntries, s_langCount, &ctx);
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_DISPLAY), nullptr,
                s_igForceTab == STAB_DISPLAY ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_DISPLAY;
            ImGui::BeginChild("##displayPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRenderDisplayTab(&ctx);
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_SKIN), nullptr,
                s_igForceTab == STAB_SKIN ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_SKIN;
            ImGui::BeginChild("##skinPanelIG", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRenderSkinTab(&ctx);
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
#if IMGUI_SETTINGS_3D_TAB
        if (present[STAB_3D] &&
            ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_3D), nullptr,
                s_igForceTab == STAB_3D ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_3D;
            ImGui::BeginChild("##view3dPanelIG", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRender3dTab(&ctx);
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
#endif
        if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_SOUND), nullptr,
                s_igForceTab == STAB_SOUND ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_SOUND;
            ImGui::BeginChild("##soundPanelIG", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRenderSoundTab(&ctx);
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(langGetText(STR_LV_WIN_CONTROLS), nullptr,
                s_igForceTab == STAB_CONTROLS ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_CONTROLS;
            ImGui::BeginChild("##controlsPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRenderControlsTab(&ctx);
            if (uiModeIsTablet() || inputGamepadIsConnected()) {
                bool relSteering = !inputTouchGetAbsoluteSteering();
                if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_RELSTEER), &relSteering,
                                        langGetText(STR_DLGSETTINGS_RELSTEER_TIP))) {
                    inputTouchSetAbsoluteSteering(!relSteering);
                }
            }

            if (inputGamepadIsConnected()) {
                settingsRowNote("Gamepad: connected");

                float s = g_gamepadScrollSensitivity;
                settingsRowLabel("Scroll sensitivity");
                if (ImGui::SliderFloat("##scrollsensitivity", &s, 0.25f, 4.0f, "%.2fx")) {
                    if (s < 0.25f) s = 0.25f;
                    if (s > 4.0f)  s = 4.0f;
                    g_gamepadScrollSensitivity = s;
                }
            }
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_GAMEHUD), nullptr,
                s_igForceTab == STAB_GAMEHUD ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_GAMEHUD;
            ImGui::BeginChild("##gamehudPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRenderGameHudTab(&ctx);
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
#if !defined(__EMSCRIPTEN__)
        if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_HOSTING), nullptr,
                s_igForceTab == STAB_HOSTING ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_HOSTING;
            ImGui::BeginChild("##hostingPanelIG", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            settingsRowsBegin("##rows");
            imguiSettingsRenderHostingTab(&ctx);
            settingsRowsEnd();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
#endif
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
        if (present[STAB_WORKSHOP] &&
            ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_WORKSHOP_HEADING), nullptr,
                s_igForceTab == STAB_WORKSHOP ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_WORKSHOP;
            ImGui::BeginChild("##workshopPanelIG", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            imguiSettingsWorkshopSection();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
#endif
        if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_SESSION), nullptr,
                s_igForceTab == STAB_LAST ? ImGuiTabItemFlags_SetSelected : 0)) {
            s_igActiveTab = STAB_LAST;
            ImGui::BeginChild("##sessionPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
            /* File actions. Save Map is reachable on the touch layout, on a
               mobile tablet's classic screen and under a controller (the
               desktop has the menu bar); Leave Game on the touch layout and
               on mobile, where no menu bar offers it. */
            const bool mobileRows = uiModeIsTablet() || BOLO_MOBILE;
            if (mobileRows || uiShouldUseControllerMode()) {
                if (ImGui::Button(langGetText(STR_MENU_SAVE_MAP), ImVec2(-1, 0))) {
                    windowSaveMap(cs);
                    s_showSettings = false;
                }
                imguiHandOnHover();
                if (mobileRows) {
                    if (ImGui::Button(langGetText(STR_MENU_LEAVE_GAME), ImVec2(-1, 0))) {
                        windowNewGame();
                    }
                    imguiHandOnHover();
                }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
            }

            /* ---- Game ---- The one setting on this tab is a row like the
               other tabs' settings; the actions around it stay full width. */
            ImGui::SeparatorText(langGetText(STR_DLGSETTINGS_GAME));
            {
                settingsRowsBegin("##rows");
                bool anp = (bool)allowNewPlayers;
                if (settingsRowCheckbox(langGetText(STR_ALLOW_NEW_PLAYERS), &anp)) {
                    windowMenuAllowNewPlayers_toggle(cs);
                }
                settingsRowsEnd();
            }

            /* ---- Info ---- */
            ImGui::Separator();
            bool infoOpened = false;
            if (ImGui::Selectable(langGetText(STR_DLGGAMEINFO_TITLE), s_showGameInfo)) { s_showGameInfo = !s_showGameInfo; infoOpened = s_showGameInfo; }
            if (ImGui::Selectable(langGetText(STR_DLGSYSINFO_TITLE),  s_showSysInfo))  { if (!s_showSysInfo) sysInfoGraphReset(); s_showSysInfo = !s_showSysInfo; infoOpened = s_showSysInfo; }
            if (ImGui::Selectable(langGetText(STR_DLGNETINFO_TITLE),  s_showNetInfo))  { if (!s_showNetInfo) pingGraphReset();  s_showNetInfo = !s_showNetInfo; infoOpened = s_showNetInfo; }
#if BOLO_MOBILE
            /* A phone has no room for Settings and a panel side by side, so
               opening a panel puts Settings away. */
            if (infoOpened && uiModeIsTablet()) s_showSettings = false;
#else
            (void)infoOpened;
#endif

            /* ---- Brains ---- */
            if (clientSimGetAiType(cs) != aiNone) {
                ImGui::SeparatorText(langGetText(STR_MENU_BRAINS));
                bool running = luaBrainIsRunning() != 0;
                int  runIdx  = luaBrainGetRunningIndex();

                /* Manual (stop brain) entry — selected when no brain is active */
                if (ImGui::Selectable(langGetText(STR_MENU_MANUAL), !running)) {
                    if (running) {
                        luaBrainStop();
                        mlBrainStopSingleton();
                    }
                }

                /* One entry per discovered brain */
                int numBrains = luaBrainGetNum();
                if (numBrains > 0) {
                    ImGui::Separator();
                    for (int bi = 0; bi < numBrains; bi++) {
                        const char *name = luaBrainGetName(bi);
                        bool isActive    = running && (bi == runIdx);
                        if (ImGui::Selectable(name ? name : "?", isActive)) {
                            if (!isActive) {
                                const char *path = luaBrainGetPath(bi);
                                if (path) {
                                    if (luaBrainGetType(bi) == BRAIN_TYPE_ONNX) {
                                        mlBrainStartSingleton(path, name ? name : "", cs);
                                    } else {
                                        luaBrainStart(path, name ? name : "", cs);
                                    }
                                    /* Refresh settings descriptor for the new brain */
                                    luaBrainFreeSettings(s_brainSettings);
                                    s_brainSettings      = nullptr;
                                    s_brainSettingsCount = 0;
                                    s_brainSettingsOpen  = false;
                                }
                            }
                        }
                    }
                }

                /* Settings entry — only when a Lua brain is running (ONNX has no settings) */
                if (running && !mlBrainSingletonIsRunning()) {
                    ImGui::Separator();
                    if (ImGui::Button(langGetText(STR_MENU_SETTINGS))) {
                        /* Re-fetch on every open so values are current */
                        luaBrainFreeSettings(s_brainSettings);
                        s_brainSettings      = luaBrainGetSettings(&s_brainSettingsCount);
                        s_brainSettingsOpen  = true;
                    }
                }
            }

            /* ---- About ---- */
            ImGui::Separator();
            if (ImGui::Button(langGetText(STR_MENU_ABOUT))) {
                sdl3ImguiShowAbout();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    s_igForceTab = -1;

    /* Apply the Display & Sound tab's deferred outputs into the file statics
       the existing end-of-frame consumers already act on. */
    if (ctx.pendingZoom != 255)  s_pendingZoom = ctx.pendingZoom;
    if (ctx.wantAtlasRebuild)    s_pendingUiScaleRebuild = true;
    if (ctx.wantSkinReload)      s_pendingSkinReload = true;
    if (ctx.wantKeySetup)        sdl3ImguiShowKeySetup();
    if (ctx.pendingFullScreen >= 0) s_pendingFullScreen = ctx.pendingFullScreen;

    ImGui::End();
}

/* -------------------------------------------------------
 * renderMenuBar — builds the ImGui main-menu-bar frame.
 * Called inside sdl3ImguiPumpAndRender between
 * ImGui::NewFrame() and ImGui::Render().
 * ------------------------------------------------------- */
static void renderMenuBar(ClientSim *cs) {
    if (!ImGui::BeginMainMenuBar()) return;

    /* ---- File ---------------------------------------- */
    if (ImGui::BeginMenu(langGetText(STR_MENU_FILE))) {
#ifndef __EMSCRIPTEN__
        if (ImGui::MenuItem(langGetText(STR_MENU_NEW)))                       windowNewGame();
#endif
        if (ImGui::MenuItem(langGetText(STR_MENU_SAVE_MAP), KMOD_PRIMARY_LABEL "S"))        windowSaveMap(cs);
        ImGui::Separator();
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
        if (!uiModeIsTablet()) {
            /* While the overview owns the game window these open as in-window
               panels instead of pop-outs: a separate OS window would land
               behind the map the player is looking at. A pop-out already open
               when the mode is entered keeps winning — each panel returns
               early while its pop-out is up. */
            bool overviewInWindow = sdl3DrawIsOverviewInWindow();
            if (ImGui::MenuItem(langGetText(STR_DLGGAMEINFO_TITLE), nullptr,
                                overviewInWindow ? s_showGameInfo : s_popGameInfo.open)) {
                if (overviewInWindow) s_showGameInfo = !s_showGameInfo;
                else togglePopOut(&s_popGameInfo, langGetText(STR_DLGGAMEINFO_TITLE), 320, 200, 0);
            }
            if (ImGui::MenuItem(langGetText(STR_DLGSYSINFO_TITLE), nullptr,
                                overviewInWindow ? s_showSysInfo : s_popSysInfo.open)) {
                if (overviewInWindow) {
                    if (!s_showSysInfo) sysInfoGraphReset();
                    s_showSysInfo = !s_showSysInfo;
                } else togglePopOut(&s_popSysInfo, langGetText(STR_DLGSYSINFO_TITLE), 440, 600, 0);
            }
            if (ImGui::MenuItem(langGetText(STR_DLGNETINFO_TITLE), nullptr,
                                overviewInWindow ? s_showNetInfo : s_popNetInfo.open)) {
                if (overviewInWindow) {
                    if (!s_showNetInfo) pingGraphReset();
                    s_showNetInfo = !s_showNetInfo;
                } else togglePopOut(&s_popNetInfo, langGetText(STR_DLGNETINFO_TITLE), 360, 420, 0);
            }
            ImGui::Separator();
            /* The overview draws the map the player has seen, so it stays
               greyed out until a game is running — and all the way through
               full screen mode, which fills the window with that same map.
               Classic mode greys both out as well, and that is the one
               reason worth a tooltip: waiting for a game to start explains
               itself, a server rule does not. */
            const bool noOverviewMenu = overviewSuppressed();
            if (ImGui::MenuItem(langGetText(STR_MENU_MAP_OVERVIEW), KMOD_PRIMARY_LABEL "O", s_popMapOverview.open,
                                cs != nullptr && clientSimIsRunning(cs) && !gameFrontFullScreen && !noOverviewMenu)) {
                if (s_popMapOverview.open) mapOverviewClose(); else mapOverviewOpen();
            }
            if (noOverviewMenu && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", langGetText(STR_MENU_CLASSIC_MODE_TIP));
            /* No shortcut label while classic mode greys the item out:
               Alt+Enter then toggles the window's full screen instead
               (fullscreen_key.h), not this item. With the 3D view up it
               moves the 3D view between the two layouts there too. */
            const bool layoutOffered = !noOverviewMenu || s_view3dApplied;
            if (ImGui::MenuItem(langGetText(STR_MENU_OVERVIEW_IN_WINDOW),
                                layoutOffered ? "Alt+Enter" : nullptr,
                                sdl3ImguiIsOverviewInWindowOpen(),
                                cs != nullptr && clientSimIsRunning(cs) && layoutOffered)) {
                overviewInWindowChoose(!sdl3ImguiIsOverviewInWindowOpen());
            }
#if defined(WINBOLO_SCENE3D)
            if (ImGui::MenuItem("3D View", view3dKeyName(),
                                gameFrontView3d && sdl3DrawScene3dAvailable(),
                                cs != nullptr && clientSimIsRunning(cs))) {
                view3dToggle();
            }
            if (ImGui::MenuItem("Save Picture of 3D Scene", nullptr, false,
                                sdl3DrawIsScene3d())) {
                view3dSavePicture();
            }
            if (ImGui::MenuItem(langGetText(STR_PHOTO_MODE), photoKeyName(),
                                false, sdl3ImguiPhotoModeOffered())) {
                sdl3ImguiPhotoModeEnter();
            }
#endif
            if (noOverviewMenu && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", langGetText(STR_MENU_CLASSIC_MODE_TIP));
        } else {
#endif
            if (ImGui::MenuItem(langGetText(STR_DLGGAMEINFO_TITLE),    nullptr, s_showGameInfo))  s_showGameInfo  = !s_showGameInfo;
            if (ImGui::MenuItem(langGetText(STR_DLGSYSINFO_TITLE),     nullptr, s_showSysInfo))   { if (!s_showSysInfo) sysInfoGraphReset(); s_showSysInfo = !s_showSysInfo; }
            if (ImGui::MenuItem(langGetText(STR_DLGNETINFO_TITLE),     nullptr, s_showNetInfo))   { if (!s_showNetInfo) pingGraphReset(); s_showNetInfo = !s_showNetInfo; }
#ifdef __EMSCRIPTEN__
            /* The desktop pair above, with the overview as a window inside
               the canvas. Greyed out while the full screen map is up rather
               than on the app flag, which means browser full screen here. */
            ImGui::Separator();
            if (ImGui::MenuItem(langGetText(STR_MENU_MAP_OVERVIEW), KMOD_PRIMARY_LABEL "O", s_showMapOverviewPanel,
                                cs != nullptr && clientSimIsRunning(cs) && !sdl3DrawIsOverviewInWindow() &&
                                !overviewSuppressed())) {
                if (s_showMapOverviewPanel) mapOverviewClose(); else mapOverviewOpen();
            }
            if (overviewSuppressed() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", langGetText(STR_MENU_CLASSIC_MODE_TIP));
            /* No shortcut label while classic mode greys the item out, as
               on the desktop: the key does not open it then. */
            /* The item does what Alt+Enter does (fullScreenActionNow): with
               the 3D view on, the frame comes up with the 3D picture in the
               map's place. */
            const bool pageFull = cs != nullptr && clientSimIsRunning(cs) &&
                                  fullScreenActionNow(cs) == FULLSCREEN_KEY_WINDOW;
            if (ImGui::MenuItem(langGetText(STR_MENU_OVERVIEW_IN_WINDOW),
                                overviewSuppressed() ? nullptr : "Alt+Enter",
                                pageFull ? (bool)gameFrontFullScreen : sdl3DrawIsOverviewInWindow(),
                                cs != nullptr && clientSimIsRunning(cs) && !overviewSuppressed())) {
                sdl3ImguiToggleFullScreen(cs);
            }
            if (overviewSuppressed() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", langGetText(STR_MENU_CLASSIC_MODE_TIP));
#endif
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
        }
#endif
#if !(defined(__APPLE__) && TARGET_OS_IOS)
        /* An iOS app does not quit itself; File > New goes back to the menu. */
        ImGui::Separator();
#endif
#if defined(__APPLE__) && TARGET_OS_IOS
#elif !defined(__EMSCRIPTEN__)
        if (ImGui::MenuItem(langGetText(STR_MENU_EXIT)))                     windowSetQuitting();
#else
        if (ImGui::MenuItem(langGetText(STR_MENU_LEAVE_GAME)))               windowLeaveGame();
#endif
        ImGui::EndMenu();
    }

    /* ---- Edit ---------------------------------------- */
    if (ImGui::BeginMenu(langGetText(STR_MENU_EDIT))) {
#ifndef __EMSCRIPTEN__
        /* The web canvas follows the page, so it has no window size to pick. */
        if (ImGui::BeginMenu(langGetText(STR_MENU_WINDOW_SIZE))) {
            /* Get display bounds to disable sizes that don't fit */
            int dispW = 99999, dispH = 99999;
            if (s_window) {
                SDL_DisplayID dispID = SDL_GetDisplayForWindow(s_window);
                SDL_Rect usable;
                if (SDL_GetDisplayUsableBounds(dispID, &usable)) {
                    dispW = usable.w;
                    dispH = usable.h;
                }
            }
            /* Cardinal sizes: width = zoom * 515, height = zoom * 325 + MENU_BAR_HEIGHT */
            bool fit1x = (1 * SDL3_SCREEN_W <= dispW) && (1 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);
            bool fit2x = (2 * SDL3_SCREEN_W <= dispW) && (2 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);
            bool fit3x = (3 * SDL3_SCREEN_W <= dispW) && (3 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);
            bool fit4x = (4 * SDL3_SCREEN_W <= dispW) && (4 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);

            auto requiresTip = [](int zoom) {
                MessageArgs args = {};
                args.number = zoom * SDL3_SCREEN_W;
                args.number2 = zoom * SDL3_SCREEN_H + MENU_BAR_HEIGHT;
                ImGui::SetTooltip("%s", langGetTextFmt(STR_MENU_REQUIRES, &args));
            };
            ImGui::BeginDisabled(!fit1x);
            if (ImGui::MenuItem(langGetText(STR_MENU_NORMAL), nullptr, zoomFactor == ZOOM_FACTOR_NORMAL)) s_pendingZoom = ZOOM_FACTOR_NORMAL;
            if (!fit1x && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                requiresTip(1);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!fit2x);
            if (ImGui::MenuItem(langGetText(STR_MENU_DOUBLE), nullptr, zoomFactor == ZOOM_FACTOR_DOUBLE)) s_pendingZoom = ZOOM_FACTOR_DOUBLE;
            if (!fit2x && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                requiresTip(2);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!fit3x);
            if (ImGui::MenuItem(langGetText(STR_MENU_TRIPLE), nullptr, zoomFactor == ZOOM_FACTOR_TRIPLE)) s_pendingZoom = ZOOM_FACTOR_TRIPLE;
            if (!fit3x && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                requiresTip(3);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!fit4x);
            if (ImGui::MenuItem(langGetText(STR_MENU_QUAD),   nullptr, zoomFactor == ZOOM_FACTOR_QUAD))   s_pendingZoom = ZOOM_FACTOR_QUAD;
            if (!fit4x && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                requiresTip(4);
            ImGui::EndDisabled();
#if !(defined(__APPLE__) && TARGET_OS_IOS)
            /* An iOS window cannot be resized; Custom (resizable) stays off
               the iPad's desktop layout. */
            ImGui::Separator();
            if (ImGui::MenuItem(langGetText(STR_MENU_CUSTOM_RESIZABLE), nullptr, zoomFactor == ZOOM_FACTOR_CUSTOM)) s_pendingZoom = ZOOM_FACTOR_CUSTOM;
#endif
            ImGui::EndMenu();
        }
#endif

        if (ImGui::MenuItem(langGetText(STR_MENU_SMOOTH_SCROLLING), nullptr, (bool)smoothScrollingEnabled)) windowSmoothScrolling_toggle();

        ImGui::Separator();
        if (ImGui::MenuItem(langGetText(STR_MENU_AUTO_SCROLLING), KMOD_PRIMARY_LABEL "A", (bool)autoScrollingEnabled)) windowAutomaticScrolling_toggle(cs);
        if (ImGui::MenuItem(langGetText(STR_MENU_SHOW_GUNSIGHT),  KMOD_PRIMARY_LABEL "G", (bool)showGunsight))        windowShowGunsight_toggle(cs);

        if (ImGui::BeginMenu(langGetText(STR_MENU_MSG_NAMES_SUB))) {
            if (ImGui::MenuItem(langGetText(STR_SHORT), nullptr, labelMsg == lblShort)) windowSetMessageLabelLen(cs, lblShort);
            if (ImGui::MenuItem(langGetText(STR_LONG),  nullptr, labelMsg == lblLong))  windowSetMessageLabelLen(cs, lblLong);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(langGetText(STR_MENU_TANK_LABELS_SUB))) {
            if (ImGui::MenuItem(langGetText(STR_NONE),               KMOD_PRIMARY_LABEL "1", labelTank == lblNone))  windowSetTankLabelLen(cs, lblNone);
            if (ImGui::MenuItem(langGetText(STR_SHORT),              KMOD_PRIMARY_LABEL "2", labelTank == lblShort)) windowSetTankLabelLen(cs, lblShort);
            if (ImGui::MenuItem(langGetText(STR_LONG),               KMOD_PRIMARY_LABEL "3", labelTank == lblLong))  windowSetTankLabelLen(cs, lblLong);
            if (ImGui::MenuItem(langGetText(STR_MENU_NO_OWN_LABEL),  nullptr, !(bool)labelSelf))       windowLabelOwnTank_toggle(cs);
            ImGui::EndMenu();
        }

        if (ImGui::MenuItem(langGetText(STR_MENU_PILLBOX_LABELS), KMOD_PRIMARY_LABEL "P", (bool)showPillLabels)) windowShowPillLabels_toggle(cs);
        if (ImGui::MenuItem(langGetText(STR_MENU_BASE_LABELS),    KMOD_PRIMARY_LABEL "B", (bool)showBaseLabels)) windowShowBaseLabels_toggle(cs);

        ImGui::EndMenu();
    }

    /* ---- WinBolo ------------------------------------- */
    if (ImGui::BeginMenu(langGetText(STR_MENU_WINBOLO))) {
        if (ImGui::MenuItem(langGetText(STR_ALLOW_NEW_PLAYERS),    nullptr, (bool)allowNewPlayers))           windowMenuAllowNewPlayers_toggle(cs);
        if (ImGui::MenuItem(langGetText(STR_MENU_SETKEYS),         KMOD_PRIMARY_LABEL "K"))                                 sdl3ImguiShowKeySetup();
        {
#ifdef __EMSCRIPTEN__
            /* The server refuses a name change from a web player, so the web
             * offers it only in a game this page runs itself: practice and
             * the tutorial, which have a local server. */
            const bool canChangeName = (gameFrontGetServerSim() != nullptr);
#else
            const bool canChangeName = true;
#endif
            if (ImGui::MenuItem(langGetText(STR_DLGCHANGENAME_TITLE), nullptr, false, canChangeName)) s_showChangeName = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem(langGetText(STR_MENU_SOUND_EFFECTS),   nullptr, (bool)soundEffects))              windowSoundEffects_toggle();
        if (ImGui::MenuItem(langGetText(STR_MENU_BACKGROUND_SOUND),nullptr, (bool)backgroundSound))           windowBackgroundSoundChange_toggle();
        if (ImGui::MenuItem(langGetText(STR_MENU_SOUND_KEEPALIVE), nullptr, (bool)useSoundKeepalive))         windowSoundKeepalive();
        {
            int vol = soundVolume;
            const float sliderW = 160.0f;
            ImGui::TextUnformatted(langGetText(STR_MENU_VOLUME));
            ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - sliderW);
            ImGui::SetNextItemWidth(sliderW);
            if (ImGui::SliderInt("##volume", &vol, 0, 100, "%d%%")) {
                windowSetSoundVolume(vol);
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem(langGetText(STR_MENU_NEWSWIRE_MSGS),   nullptr, (bool)showNewswireMessages))      windowMenuNewswire_toggle(cs);
        if (ImGui::MenuItem(langGetText(STR_MENU_ASSISTANT_MSGS),  nullptr, (bool)showAssistantMessages))     windowMenuAssistant_toggle(cs);
        if (ImGui::MenuItem(langGetText(STR_MENU_AI_MSGS),         nullptr, (bool)showAIMessages))            windowMenuAI_toggle(cs);
        if (ImGui::MenuItem(langGetText(STR_MENU_NETSTATUS_MSGS),  nullptr, (bool)showNetworkStatusMessages)) windowMenuNetwork_toggle(cs);
        if (ImGui::MenuItem(langGetText(STR_MENU_NETDEBUG_MSGS),   nullptr, (bool)showNetworkDebugMessages))  windowMenuNetworkDebug_toggle(cs);
        ImGui::Separator();
        {
            /* Same rule the players panel and the Players menu use. */
            AllianceActionState al = allianceActionState(cs);
            if (ImGui::MenuItem(langGetText(STR_REQUEST_ALLIANCE),     KMOD_PRIMARY_LABEL "R", false, al.canRequest)) {
                clientSimRequestAllianceSelected(cs);
                sdl3ImguiNoteAllianceRequested();
            }
            if (al.rankedGame && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", langGetText(STR_ALLIANCE_RANKED_DISABLED));
            }
            if (ImGui::MenuItem(langGetText(STR_LEAVE_ALLIANCE), nullptr, false, al.canLeave))
                clientSimLeaveAllianceSelf(cs);
        }

        ImGui::Separator();
        if (ImGui::MenuItem(langGetText(STR_MENU_SETTINGS),        SETTINGS_SHORTCUT_LABEL))                  sdl3ImguiOpenSettings();
        /* Pause Game, or Resume Game while a pause is on. In a running single
           player game, and in a network game where the server lets players
           pause; elsewhere neither the item nor its separator is drawn. Greyed
           while it cannot be used. The macOS native bar reads the same
           control through populateMacMenuState. */
        {
            const ClientPauseControl pc = pauseControlNow(cs);
            if (pc.state != CLIENT_PAUSE_CONTROL_HIDDEN) {
                char label[160];
                pauseControlLabel(pc, label, sizeof(label));
                SDL_strlcat(label, "###pausegame", sizeof(label));
                ImGui::Separator();
                if (ImGui::MenuItem(label, KMOD_PRIMARY_LABEL "Shift+G", false,
                                    pc.state == CLIENT_PAUSE_CONTROL_ENABLED))
                    pauseControlAct(cs, pc);
            }
        }
        ImGui::EndMenu();
    }

    /* ---- Players ------------------------------------- */
    /* Widen the popup so flag + platform/WBN/Steam icons + name + ping +
     * checkmark can all fit on one row without overlap. */
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f, 0.0f),
                                        ImVec2(FLT_MAX, FLT_MAX));
    /* A full 16-slot roster plus the alliance/vote footer can make this
     * dropdown taller than the window; cap it to the work area so ImGui
     * adds a scrollbar instead of clipping the bottom rows off-screen. */
    {
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0),
                                            ImVec2(FLT_MAX, vp->WorkSize.y));
    }
    if (ImGui::BeginMenu(langGetText(STR_MENU_PLAYERS))) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
        if (!uiModeIsTablet()) {
            /* Checked when the pop-out is open; picking it raises and focuses
               that window rather than closing it, matching Ctrl+M. While the
               overview owns the game window it toggles the in-window panel
               instead, for the same reason the File menu's dialogs do. */
            bool overviewInWindow = sdl3DrawIsOverviewInWindow();
            if (ImGui::MenuItem(langGetText(STR_MENU_SEND_MESSAGE), KMOD_PRIMARY_LABEL "M",
                                overviewInWindow ? s_showSendMsg : s_popSendMsg.open)) {
                if (overviewInWindow) {
                    s_showSendMsg = !s_showSendMsg;
                    if (s_showSendMsg) { s_sendMsgFocusInput = true; s_closeMenuPopups = true; }
                } else sendMsgPopOutShow();
            }
        } else {
#endif
            if (ImGui::MenuItem(langGetText(STR_MENU_SEND_MESSAGE), KMOD_PRIMARY_LABEL "M")) {
                s_showSendMsg = !s_showSendMsg;
                if (s_showSendMsg) { s_sendMsgFocusInput = true; s_closeMenuPopups = true; }
            }
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
        }
#endif
        /* A checked item that turns the panel off again. It used to show and
           raise only, so the tick appeared but clicking it once it was ticked
           did nothing — a checkbox that will not come unchecked.

           The show-and-raise rule still holds for the KEYBOARD shortcut, and
           for the same reason sdl3ImguiSendMsgShortcut gives: that key press
           lands on the main window, so a toggle would close the pop-out the
           player was asking to bring forward. Clicking a ticked menu item is
           not that — it is an explicit "put it away".

           Both states are tested: the desktop pop-out and the in-window
           panel. A desktop build in controller mode uses the in-window one
           (see sdl3ImguiShowPlayersPanel), so reading only s_popPlayers would
           leave the item unticked with the panel plainly on screen.

           The macOS native item is the same checked toggle, driven by
           MacMenuState.playersPanelShown, so the two bars agree. */
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
        if (!uiModeIsTablet()) {
            const bool panelShown = playersPanelShown();
            if (ImGui::MenuItem(langGetText(STR_MENU_PLAYERS_PANEL), KMOD_PRIMARY_LABEL "Shift+P",
                                panelShown))
                sdl3ImguiShowPlayersPanel(!panelShown);
        } else {
#endif
            if (ImGui::MenuItem(langGetText(STR_MENU_PLAYERS_PANEL), KMOD_PRIMARY_LABEL "Shift+P",
                                playersPanelShown()))
                sdl3ImguiShowPlayersPanel(!playersPanelShown());
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
        }
#endif
        ImGui::Separator();
        if (ImGui::Selectable(langGetText(STR_MENU_SELECT_ALL),    false, ImGuiSelectableFlags_NoAutoClosePopups))   clientSimCheckAllNonePlayers(cs, true);
        if (ImGui::Selectable(langGetText(STR_MENU_SELECT_NONE),   false, ImGuiSelectableFlags_NoAutoClosePopups))   clientSimCheckAllNonePlayers(cs, false);
        if (ImGui::Selectable(langGetText(STR_MENU_SELECT_ALLIES), false, ImGuiSelectableFlags_NoAutoClosePopups))   clientSimCheckAlliedPlayers(cs);
        if (ImGui::Selectable(langGetText(STR_MENU_SELECT_NEARBY), false, ImGuiSelectableFlags_NoAutoClosePopups))   clientSimCheckNearbyPlayers(cs);
        /* Who we are allied with, for the coloured indicator and the bot chip
         * on each roster row below. The Request / Leave items further down ask
         * allianceActionState instead, so this loop decides nothing. */
        BYTE self = clientSimGetMyPlayerNum(cs);
        bool isAlly[MAX_PLAYERS] = {};
        for (int i = 0; i < MAX_PLAYERS; i++) {
            if (s_playerEnabled[i] && i != self) {
                isAlly[i] = clientSimIsPlayerAlly(cs, self, (BYTE)i);
            }
        }

        ImGui::Separator();
        for (int i = 0; i < MAX_PLAYERS; i++) {
            const char *label = s_playerEnabled[i] ? s_playerName[i] : nullptr;
            char defLabel[16];
            if (!label || label[0] == '\0') {
                snprintf(defLabel, sizeof(defLabel), "%d", i + 1);
                label = defLabel;
            }
            if (s_playerEnabled[i] && i != self) {
                /* Colored alliance indicator: green = ally, red = enemy */
                if (isAlly[i]) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.9f, 0.0f, 1.0f));
                } else {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.9f, 0.0f, 0.0f, 1.0f));
                }
                ImGui::TextUnformatted("*"); /* alliance indicator */
                ImGui::PopStyleColor();
                ImGui::SameLine();
            }
            /* Render flag icon inline before player name. Skipped for
             * bots — the brain icon emitted by renderPlayerName below
             * takes the platform-icon slot and stands in for both. */
            if (s_playerEnabled[i] && !(s_playerFlags[i] & PLAYER_FLAG_BOT)
                && s_playerCountry[i][0] != '\0') {
                if (drawCountryFlagWithTip(s_playerCountry[i])) {
                    ImGui::SameLine();
                }
            }
            if (s_playerEnabled[i]) {
                /* Row layout: flag, icons, name, ping, check. Icons go inline
                 * right after the flag (before the name); the checkmark sits
                 * at the right edge of the popup, to the right of the ping. */
                ensureWbnIconsLoaded();
                ensurePlatformIconsLoaded();
                uint8_t pflags = s_playerFlags[i];
                uint8_t pct    = s_playerClientType[i];
                /* Same chip the panel gives it. This row starts its icon run
                 * on the line's top, so it does not ask to keep the y. */
                RenderPlayerNameOpts nameOpts = { isAlly[i], false };
                renderPlayerNameEx(NULL, pflags, pct, "", false, &nameOpts);

                ImGuiContext &g = *GImGui;
                float checkSz = g.FontSize * 0.866f;
                float spacing = ImGui::GetStyle().ItemSpacing.x;

                /* Build ping string */
                char pingStr[16];
                if (s_playerPing[i] > 0) {
                    snprintf(pingStr, sizeof(pingStr), "%dms", (int)s_playerPing[i]);
                } else {
                    snprintf(pingStr, sizeof(pingStr), "---");
                }
                float pingWidth = ImGui::CalcTextSize(pingStr).x;

                /* Anchor everything to the row's right edge (window-local). */
                float rowRightX   = ImGui::GetContentRegionMax().x;
                float checkLocalX = rowRightX - checkSz;
                float pingLocalX  = checkLocalX - spacing - pingWidth;
                float nameWidth   = pingLocalX - ImGui::GetCursorPosX() - spacing;
                if (nameWidth < 1.0f) nameWidth = 1.0f;

                /* Selectable player name (fills the slot between icons and ping). */
                char selectLabel[64];
                snprintf(selectLabel, sizeof(selectLabel), "%s##sel%d", label, i);
                /* Off the field, and drawn at the same 45% the lobby and the
                 * players panel use for it. Here the name is the item's own
                 * label rather than text over it, so the row's hover tint
                 * fades with the name — the row stays clickable, and ticking
                 * a seat between waves still does what it did. */
                const bool mUnfielded = clientSimSlotIsUnfielded(cs, (BYTE)i);
                if (mUnfielded) {
                    ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                                        ImGui::GetStyle().Alpha * 0.45f);
                }
                if (ImGui::Selectable(selectLabel, false, ImGuiSelectableFlags_NoAutoClosePopups,
                                      ImVec2(nameWidth, 0))) {
                    clientSimTogglePlayerCheckState(cs, (BYTE)i);
                }
                if (mUnfielded) {
                    ImGui::PopStyleVar();
                }
                imguiHandOnHover();

                /* Ping with color coding — anchored just left of the checkmark slot. */
                ImGui::SameLine(pingLocalX);
                ImVec4 pingColor = imguiPingBandColor(
                    cs ? clientSimGetPlayerPingBand(cs, (BYTE)i)
                       : pingBandClassify(s_playerPing[i]));
                ImGui::PushStyleColor(ImGuiCol_Text, pingColor);
                ImGui::TextUnformatted(pingStr);
                ImGui::PopStyleColor();

                /* Checkmark at the far right of the popup, right of the ping. */
                if (s_playerChecked[i]) {
                    float checkScreenX = ImGui::GetWindowPos().x + checkLocalX;
                    ImVec2 pos = ImVec2(checkScreenX,
                                        ImGui::GetItemRectMin().y + g.FontSize * 0.134f * 0.5f);
                    ImGui::RenderCheckMark(ImGui::GetWindowDrawList(), pos,
                                           ImGui::GetColorU32(ImGuiCol_Text), checkSz);
                }
            } else {
                ImGui::MenuItem(label, nullptr, false, false);
            }
        }
        ImGui::Separator();
        {
            /* Both entries, always, with the one that does not apply greyed —
             * the pair reads the same here, in the players panel and in the
             * WinBolo menu, instead of each surface showing a different one
             * of the two depending on the moment. All three ask
             * allianceActionState, so they cannot drift apart again. */
            AllianceActionState al = allianceActionState(cs);
            if (ImGui::MenuItem(langGetText(STR_REQUEST_ALLIANCE), nullptr,
                                false, al.canRequest)) {
                clientSimRequestAllianceSelected(cs);
                sdl3ImguiNoteAllianceRequested();
            }
            if (al.rankedGame && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", langGetText(STR_ALLIANCE_RANKED_DISABLED));
            }
            if (ImGui::MenuItem(langGetText(STR_LEAVE_ALLIANCE), nullptr,
                                false, al.canLeave)) {
                clientSimLeaveAllianceSelf(cs);
            }
        }
        /* In-game vote menu — only on lobby-enabled servers (the server
         * rejects votes without a lobby to return to). */
        if (clientSimIsLobbyAvailable(cs)) {
            ImGui::Separator();
            bool running = clientSimGetNetStatus(cs) == netRunning;
            int activeTeams = 0;
            bool teamSeen[17] = {0};
            if (running) {
                for (int i = 0; i < MAX_PLAYERS; i++) {
                    const ClientLobbySlot *ls = clientSimGetLobbySlot(cs, (BYTE)i);
                    if (!ls || !ls->connected || ls->isBot) continue;
                    uint8_t t = ls->teamNumber;
                    if (t == 0 || t > 16) continue;
                    if (!teamSeen[t]) { teamSeen[t] = true; activeTeams++; }
                }
            }

            if (ImGui::MenuItem(langGetText(STR_VOTE_BACK_TO_LOBBY), nullptr, false, running)) {
                clientSimNetSendGameVoteToggle(cs, GAME_VOTE_KIND_BACK_TO_LOBBY,
                                               GAME_VOTE_TOGGLE_OPEN_ONLY);
                clientSimSetGameVoteWidgetVisible(cs, GAME_VOTE_KIND_BACK_TO_LOBBY, true);
            }
            if (!running && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", langGetText(STR_VOTE_NEEDS_RUNNING_TIP));
            }

            const ClientLobbySlot *meSlot =
                clientSimGetLobbySlot(cs, clientSimGetMyPlayerNum(cs));
            bool meUnassigned = (meSlot && meSlot->teamNumber == 0);
            bool surrEnabled = running && (activeTeams == 2) && !meUnassigned;
            if (ImGui::MenuItem(langGetText(STR_VOTE_SURRENDER), nullptr, false, surrEnabled)) {
                clientSimNetSendGameVoteToggle(cs, GAME_VOTE_KIND_SURRENDER,
                                               GAME_VOTE_TOGGLE_OPEN_ONLY);
                clientSimSetGameVoteWidgetVisible(cs, GAME_VOTE_KIND_SURRENDER, true);
            }
            if (!surrEnabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (!running) {
                    ImGui::SetTooltip("%s", langGetText(STR_VOTE_NEEDS_RUNNING_TIP));
                } else if (meUnassigned) {
                    ImGui::SetTooltip("%s", langGetText(STR_VOTE_SURRENDER_PICK_TEAM_TIP));
                } else {
                    ImGui::SetTooltip("%s", langGetText(STR_VOTE_SURRENDER_TWO_TEAMS_TIP));
                }
            }

            /* Re-open the floating widget for an in-flight vote whose popup was
             * closed (X'd). One entry per such vote, only when the local player
             * may see it (surrender stays private to the surrendering team). */
            static const uint8_t showKinds[] = {
                GAME_VOTE_KIND_BACK_TO_LOBBY, GAME_VOTE_KIND_SURRENDER
            };
            for (size_t k = 0; k < sizeof(showKinds) / sizeof(showKinds[0]); k++) {
                uint8_t vk = showKinds[k];
                ClientGameVoteSnapshot vs = {};
                if (!clientSimGetGameVote(cs, vk, &vs)) continue;
                if (vs.active != GAME_VOTE_ACTIVE_RUNNING) continue;
                if (vs.widgetVisible) continue;
                if (!localCanAnswerGameVote(cs, &vs)) continue;
                const char *vnm = (vk == GAME_VOTE_KIND_BACK_TO_LOBBY)
                                  ? langGetText(STR_VOTE_BACK_TO_LOBBY)
                                  : langGetText(STR_VOTE_SURRENDER);
                MessageArgs vargs = {};
                SDL_snprintf(vargs.string1, sizeof(vargs.string1), "%s", vnm);
                char lbl[128];
                snprintf(lbl, sizeof(lbl), "%s",
                         langGetTextFmt(STR_VOTE_SHOW, &vargs));
                if (ImGui::MenuItem(lbl))
                    clientSimSetGameVoteWidgetVisible(cs, vk, true);
            }
        }
        ImGui::EndMenu();
    }

    /* ---- Brains -------------------------------------- */
    /* Brains also holds Info Overlay, the scenario panel toggles, so it is
       open to a game with a panel even where the server allows no brains.
       The brain items are left out then: a list of brains nobody may pick
       is noise. */
    scnPanelViewsSync(cs);
    const bool aiAllowed = clientSimGetAiType(cs) != aiNone;
    if (ImGui::BeginMenu(langGetText(STR_MENU_BRAINS),
                         aiAllowed ||
                             ((scnPanelAnyListed() || s_scnText.menuListed) &&
                              scnPanelCanReopen()))) {
        if (aiAllowed) {
            bool running = luaBrainIsRunning() != 0;
            int  runIdx  = luaBrainGetRunningIndex();

            /* Manual (stop brain) entry — checked when no brain is active */
            if (ImGui::MenuItem(langGetText(STR_MENU_MANUAL), nullptr, !running)) {
                if (running) {
                    luaBrainStop();
                    mlBrainStopSingleton();
                }
            }

            /* One entry per discovered brain */
            int numBrains = luaBrainGetNum();
            if (numBrains > 0) {
                ImGui::Separator();
                for (int bi = 0; bi < numBrains; bi++) {
                    const char *name = luaBrainGetName(bi);
                    bool isActive    = running && (bi == runIdx);
                    if (ImGui::MenuItem(name ? name : "?", nullptr, isActive)) {
                        if (!isActive) {
                            const char *path = luaBrainGetPath(bi);
                            if (path) {
                                if (luaBrainGetType(bi) == BRAIN_TYPE_ONNX) {
                                    mlBrainStartSingleton(path, name ? name : "", cs);
                                } else {
                                    luaBrainStart(path, name ? name : "", cs);
                                }
                                /* Refresh settings descriptor for the new brain */
                                luaBrainFreeSettings(s_brainSettings);
                                s_brainSettings      = nullptr;
                                s_brainSettingsCount = 0;
                                s_brainSettingsOpen  = false;
                            }
                        }
                    }
                }
            }

            /* Settings entry — only when a Lua brain is running (ONNX has no settings) */
            if (running && !mlBrainSingletonIsRunning()) {
                ImGui::Separator();
                if (ImGui::MenuItem(langGetText(STR_MENU_SETTINGS))) {
                    /* Re-fetch on every open so values are current */
                    luaBrainFreeSettings(s_brainSettings);
                    s_brainSettings      = luaBrainGetSettings(&s_brainSettingsCount);
                    s_brainSettingsOpen  = true;
                }
            }
        }

        renderScnPanelMenuItems(aiAllowed);

        ImGui::EndMenu();
    }

    /* ---- Help ---------------------------------------- */
    if (ImGui::BeginMenu(langGetText(STR_MENU_HELP))) {
#ifndef __EMSCRIPTEN__
        if (ImGui::MenuItem(langGetText(STR_MENU_HELP)))  { /* TODO: open help file */ }
#endif
        if (ImGui::MenuItem(langGetText(STR_MENU_ABOUT))) aboutPopupOpen();
        ImGui::EndMenu();
    }

    ImGui::EndMainMenuBar();
}

/* -------------------------------------------------------
 * Windows aspect ratio enforcement via window subclassing
 * ------------------------------------------------------- */
#ifdef _WIN32
#include <commctrl.h>  /* SetWindowSubclass */
#ifdef _MSC_VER
#pragma comment(lib, "comctl32.lib")
#endif

#define ASPECT_SUBCLASS_ID 1

/* Snap indicator: 0 = not snapped, 1-4 = snapped to that zoom level */
static int s_snapIndicator = 0;
static HWND s_snapPopup = NULL;

static HFONT s_snapFont = NULL;

static void showSnapPopup(HWND parent, const char *text) {
    if (!s_snapFont) {
        s_snapFont = CreateFontA(32, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  DEFAULT_PITCH, "Segoe UI");
    }
    if (!s_snapPopup) {
        s_snapPopup = CreateWindowExA(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            "STATIC", text,
            WS_POPUP | WS_VISIBLE | SS_CENTER | SS_CENTERIMAGE,
            0, 0, 120, 50,
            NULL, NULL, GetModuleHandle(NULL), NULL);  /* No parent - standalone top-level */
    } else {
        SetWindowTextA(s_snapPopup, text);
    }
    SendMessageA(s_snapPopup, WM_SETFONT, (WPARAM)s_snapFont, TRUE);
    /* Position at bottom-right of parent */
    RECT rc;
    GetWindowRect(parent, &rc);
    int popX = rc.right - 130;
    int popY = rc.bottom - 60;
    SetWindowPos(s_snapPopup, HWND_TOPMOST, popX, popY, 120, 50, SWP_SHOWWINDOW);

    /* Force immediate repaint by drawing directly */
    HDC hdc = GetDC(s_snapPopup);
    if (hdc) {
        RECT clientRc = {0, 0, 120, 50};
        HBRUSH bgBrush = CreateSolidBrush(RGB(50, 50, 50));
        FillRect(hdc, &clientRc, bgBrush);
        DeleteObject(bgBrush);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(255, 255, 255));
        SelectObject(hdc, s_snapFont);
        DrawTextA(hdc, text, -1, &clientRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        ReleaseDC(s_snapPopup, hdc);
    }
}

static void hideSnapPopup(void) {
    if (s_snapPopup) {
        ShowWindow(s_snapPopup, SW_HIDE);
    }
}

/* Subclass procedure to enforce aspect ratio during live resize.
   WM_SIZING provides the drag rect which we modify in place.
   WM_GETMINMAXINFO enforces 1x minimum size.
   Snaps to cardinal sizes (1x-4x) within 2 pixels. */
static LRESULT CALLBACK aspectSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                            UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    (void)uIdSubclass; (void)dwRefData;
    if (msg == WM_ENTERSIZEMOVE) {
        s_inModalResize = true;
    }
    if (msg == WM_GETMINMAXINFO) {
        /* Enforce the 1x minimum client size.  The minimum is fixed at 1x (the
           UI scale instead demotes to fit the window), so the window can always
           reach the size where fonts drop to 1.0x. */
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        RECT clientRect = {0, 0,
                           (LONG)SDL3_SCREEN_W,
                           (LONG)(SDL3_SCREEN_H + MENU_BAR_HEIGHT)};
        DWORD style = (DWORD)GetWindowLongPtr(hwnd, GWL_STYLE);
        DWORD exStyle = (DWORD)GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        AdjustWindowRectEx(&clientRect, style, FALSE, exStyle);
        mmi->ptMinTrackSize.x = clientRect.right - clientRect.left;
        mmi->ptMinTrackSize.y = clientRect.bottom - clientRect.top;
        return 0;
    }
    if (msg == WM_SIZING) {
        RECT *rect = (RECT *)lParam;
        int winW = rect->right - rect->left;
        int winH = rect->bottom - rect->top;

        /* Calculate frame size (title bar + borders) */
        RECT clientRect = {0, 0, 100, 100};
        RECT windowRect = clientRect;
        DWORD style = (DWORD)GetWindowLongPtr(hwnd, GWL_STYLE);
        DWORD exStyle = (DWORD)GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        AdjustWindowRectEx(&windowRect, style, FALSE, exStyle);
        int frameW = (windowRect.right - windowRect.left) - 100;
        int frameH = (windowRect.bottom - windowRect.top) - 100;

        /* Client size from window size */
        int clientW = winW - frameW;
        int clientH = winH - frameH;

        /* Content aspect ratio 515:325, plus MENU_BAR_HEIGHT menu bar inside client area.
           Always keep top-left fixed, expand right and down only.
           Use rounding (not truncation) to avoid 1px black borders. */
        int correctClientW, correctClientH;
        switch (wParam) {
            case WMSZ_TOP:
            case WMSZ_BOTTOM: {
                /* Vertical edge: keep height, adjust width to the right */
                int contentH = clientH - MENU_BAR_HEIGHT;
                correctClientW = (contentH * SDL3_SCREEN_W + SDL3_SCREEN_H / 2) / SDL3_SCREEN_H;
                correctClientH = clientH;
                break;
            }
            default: {
                /* Horizontal edges and corners: keep width, adjust height downward */
                correctClientW = clientW;
                correctClientH = (clientW * SDL3_SCREEN_H + SDL3_SCREEN_W / 2) / SDL3_SCREEN_W + MENU_BAR_HEIGHT;
                break;
            }
        }

        /* Check for snap to cardinal sizes (1x, 2x, 3x, 4x) within 1% */
        s_snapIndicator = 0;
        for (int zoom = 1; zoom <= 4; zoom++) {
            int cardinalW = zoom * SDL3_SCREEN_W;
            int cardinalH = zoom * SDL3_SCREEN_H + MENU_BAR_HEIGHT;
            int threshW = cardinalW / 100;  /* 1% threshold */
            int threshH = cardinalH / 100;
            if (threshW < 2) threshW = 2;   /* minimum 2 pixels */
            if (threshH < 2) threshH = 2;
            int diffW = correctClientW - cardinalW;
            int diffH = correctClientH - cardinalH;
            if (diffW < 0) diffW = -diffW;
            if (diffH < 0) diffH = -diffH;
            if (diffW <= threshW && diffH <= threshH) {
                correctClientW = cardinalW;
                correctClientH = cardinalH;
                s_snapIndicator = zoom;
                break;
            }
        }

        rect->right = rect->left + correctClientW + frameW;
        rect->bottom = rect->top + correctClientH + frameH;

        /* Show snap indicator popup during resize (only when snapped) */
        if (s_snapIndicator > 0) {
            const char *labels[] = {"", langGetText(STR_MENU_NORMAL), langGetText(STR_MENU_DOUBLE), langGetText(STR_MENU_TRIPLE), langGetText(STR_MENU_QUAD)};
            showSnapPopup(hwnd, labels[s_snapIndicator]);
        } else {
            hideSnapPopup();
        }
        return TRUE;
    }
    if (msg == WM_EXITSIZEMOVE) {
        s_inModalResize = false;
        /* If snapped to a cardinal size, switch to that zoom mode */
        if (s_snapIndicator > 0) {
            s_pendingZoom = (BYTE)s_snapIndicator;
            s_pendingZoomFromResize = true;  /* Don't recenter window */
        } else if (zoomFactor != ZOOM_FACTOR_CUSTOM) {
            /* Not snapped — switch to Custom mode now that resize is done */
            s_pendingZoom = ZOOM_FACTOR_CUSTOM;
            s_pendingZoomFromResize = true;
        }
        /* Hide snap indicator and clear state when resize ends */
        hideSnapPopup();
        s_snapIndicator = 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, aspectSubclassProc, ASPECT_SUBCLASS_ID);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}
#endif

/* -------------------------------------------------------
 * Public API
 * ------------------------------------------------------- */

/* Largest UI scale whose 1x dialog content still fits the current window,
   quantised to a 0.25 ladder.  Dialogs lay out in logical points against
   SDL_GetWindowSize (DPI is handled by the renderer, not here), so the fit is
   measured in those same units: window width over the 515pt content width, and
   the menu-bar-less window height over the 325pt content height.  Because the
   window is aspect-locked and the menu bar is a fixed 22pt (0 on macOS), the
   two ratios agree at every zoom step.  Floor (not round) to the ladder so the
   result never exceeds the true fit and re-overflows; a drag-resize therefore
   crosses only a handful of atlas rebuilds.  This is what lets a Large pref
   auto-demote in a small window and snap back when it grows. */
static float desktopWindowFitScale(SDL_Window *window) {
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0) return 1.0f;
    float density = 1.0f;
#if defined(__ANDROID__)
    /* An Android window is in pixels, not points: the fit and its cap are
       measured in points, as dialogComputeScale measures the preference, and
       the pixels come back in at the end. */
    density = SDL_GetWindowDisplayScale(window);
    if (density < 1.0f) density = 1.0f;
#endif
    float fitW = (float)w / density / (float)SDL3_SCREEN_W;
    float availH = (float)h / density - (float)MENU_BAR_HEIGHT;
    float fitH = (availH > 0.0f) ? availH / (float)SDL3_SCREEN_H : fitW;
    float fit = SDL_min(fitW, fitH);
    fit = (float)((int)(fit * 4.0f)) / 4.0f;   /* floor to 0.25 steps */
    if (fit < 1.0f) fit = 1.0f;
    if (fit > 2.0f) fit = 2.0f;   /* cap at the Large preset; never exceed it */
    return fit * density;
}

/* (Re)apply the main ImGui context's font atlas, style, and window minimum
   for the current UI scale.  Recomputes the scale (desktop: preference capped
   by what the window can hold; Auto follows the same window-height scale the
   front-end dialogs use, so the in-game UI matches the menu/lobby rather than
   ballooning to the game-canvas fit), rebuilds the font atlas, resets and
   re-scales the style.  Called at setup, when the
   UI-scale pref changes, and on window resize — the latter two only from the
   deferred safe point between Present and NewFrame, so the atlas swap can't
   race draw data still queued against the old texture.  Resize fires it every
   frame of a drag, so it early-outs when the quantised scale hasn't moved. */
static void applyMainContextUiScale(void) {
    if (!s_window) return;
    ImGuiIO &io = ImGui::GetIO();

    /* One scale value drives both the font size and the style metrics.
       Tablet uses FontGlobalScale below (so uiScale stays 1); Deck keeps
       its 1.5x; desktop caps the preferred scale (Small/Med/Large, or for
       Auto the front-end dialog scale) by what the window can actually hold,
       so a big font in a small window demotes to fit and restores when it
       grows.  Auto mirrors dialogComputeScale (window height vs 1080) instead
       of the game-canvas fit (window width vs the 515x325 viewport): the
       in-game window is sized as a 2x multiple of that viewport, so the fit
       would resolve to 2.0 and double the menu-bar font relative to the
       identically-windowed menu/lobby.  Sharing the dialog scale keeps them in
       step. */
    float uiScale;
    if (uiModeIsTablet())          uiScale = 1.0f;
    else if (uiModeIsSteamDeck())  uiScale = dialogDeckFontMul();  /* 1.5, unchanged */
    else {
        int winW = 0, winH = 0;
        SDL_GetWindowSize(s_window, &winW, &winH);
        float fit  = desktopWindowFitScale(s_window);
        float pref = (uiUiScaleGet() == UI_SCALE_AUTO)
                       ? dialogComputeScale(winW, winH)       /* Auto: match the dialogs */
                       : uiUiScalePresetFactor(uiUiScaleGet()); /* 1.0 / 1.5 / 2.0 */
        uiScale = SDL_min(pref, fit);
        if (uiScale < 1.0f) uiScale = 1.0f;
    }

    /* Resize events land here every frame of a drag; skip the costly atlas
       rebuild when the quantised scale hasn't actually changed.  The atlas is
       empty at first setup, so that pass always proceeds. */
    if (io.Fonts->Fonts.Size > 0 && uiScale == s_uiScale) return;
    s_uiScale = uiScale;

    /* Rebuild the font atlas at the new size.  Clear() first because
       imguiLoadBoloFont only appends; the SDL3 backend's
       ImGuiBackendFlags_RendererHasTextures contract swaps the GPU texture
       on the next RenderDrawData, so no manual texture teardown is needed.
       At setup the atlas is empty, so Clear() is a harmless no-op. */
    io.Fonts->Clear();
    imguiLoadBoloFont(18.0f * uiScale);

    /* Reset the style to a clean base before re-scaling.  ScaleAllSizes
       compounds, so re-running it on an already-scaled style would
       double-count every metric; assigning a default ImGuiStyle clears any
       prior scaling (and the fields imguiApplyBoloTheme doesn't set). */
    ImGui::GetStyle() = ImGuiStyle();
    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();

    /* Tablet mode: scale up ImGui for touch targets.
       Scale proportionally to the logical coordinate space height.
       Reference: zoom 2 → 480px height → 1.0x pixel scale. */
    if (uiModeIsTablet()) {
        /* The scale was the zoom over 2, which sizes text as a fixed share of
           the screen's height: on a phone, whose logical space is 1200 units
           for 402 points, that gave 27-point text and the newswire 43.
           Size it from the device's points instead: 17 points, the body text
           size on iOS and Android, converted into logical units through the
           window's pixel size and display scale (points on iOS, density
           independent pixels on Android, points on a desktop). Never below
           the old scale at 1, so a tablet or a desktop window in the touch
           layout keeps the size it had. */
        float ps = 1.0f;
        {
            int pxW = 0, pxH = 0;
            int logW = 0, logH = 0;
            SDL_RendererLogicalPresentation mode;
            SDL_GetWindowSizeInPixels(s_window, &pxW, &pxH);
            SDL_GetRenderLogicalPresentation(s_renderer, &logW, &logH, &mode);
            if (logH <= 0) logH = pxH;
            float displayScale = SDL_GetWindowDisplayScale(s_window);
            if (displayScale <= 0.0f) displayScale = 1.0f;
            float pointsH = (float)pxH / displayScale;
            if (pointsH > 0.0f && logH > 0) {
                float unitsPerPoint = (float)logH / pointsH;
                ps = (17.0f * unitsPerPoint) / (18.0f * 1.8f);
            }
        }
        if (ps < 1.0f) ps = 1.0f;
        io.FontGlobalScale = 1.8f * ps;
        io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
        ImGuiStyle &style = ImGui::GetStyle();
        style.FramePadding      = ImVec2(12 * ps, 8 * ps);
        style.ItemSpacing       = ImVec2(12 * ps, 8 * ps);
        style.TouchExtraPadding = ImVec2(8 * ps, 8 * ps);
        style.ScrollbarSize     = 24.0f * ps;
    } else if (uiScale > 1.0f) {
        /* Match the bumped font size with proportionally bumped layout
           metrics (FramePadding, ItemSpacing, ScrollbarSize, etc.) so
           in-game dialogs (Settings / Players / Send Message / pause
           overlay) don't clip text or overlap.  Covers Steam Deck (1.5x)
           and high-DPI / overridden desktop.  No touch padding — both use
           desktop hover/click feel. */
        ImGui::GetStyle().ScaleAllSizes(uiScale);
    }

    /* On the resizable desktop window, keep the OS window from shrinking below
       the 1x content size.  The minimum is fixed at 1x (not scaled by the UI
       scale) so the window can always reach the size where fonts demote to
       1.0x; scaling the minimum by s_uiScale would make the two circular.  The
       Deck/tablet fullscreen paths don't resize, so skip them. */
    if (!uiModeIsTablet() && !uiModeIsSteamDeck()) {
        SDL_SetWindowMinimumSize(s_window,
            SDL3_SCREEN_W, SDL3_SCREEN_H + MENU_BAR_HEIGHT);
    }
}

bool sdl3ImguiSetup(SDL_Window *window, SDL_Renderer *renderer) {
    /* Already initialised — just update the window/renderer pointers */
    if (ImGui::GetCurrentContext()) {
        s_window   = window;
        s_renderer = renderer;
        return true;
    }

    s_window   = window;
    s_renderer = renderer;

#ifdef _WIN32
    /* Subclass the window to enforce aspect ratio during live resize */
    HWND hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                              SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (hwnd) {
        SetWindowSubclass(hwnd, aspectSubclassProc, ASPECT_SUBCLASS_ID, 0);
    }
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    s_mainImguiCtx = ImGui::GetCurrentContext();
    imguiRegisterPlatformOpenUrl();

#ifdef __APPLE__
    mac_menubar_install(s_window, NULL);
#endif

    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.IniFilename  = nullptr; /* no imgui.ini — avoid filesystem clutter */

    /* Font atlas, style, and desktop window minimum for the current UI
       scale.  Factored out so the in-game UI-scale override can rebuild it
       live without a restart. */
    applyMainContextUiScale();

    if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) return false;
    if (!ImGui_ImplSDLRenderer3_Init(renderer))               return false;

    flagsCreate(renderer);
    inputGamepadInit();
    inputSourceInit();
    return true;
}

void sdl3ImguiResetFrameState(void) {
    if (!s_window || !s_renderer) return;
    /* Run one full dummy frame to put ImGui in a clean state.
       This is needed after modal dialogs may have pumped SDL
       events and left ImGui mid-frame. */
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    ImGui::EndFrame();
}

/* Did this pointer or key event happen in the main game window? Pop-outs have
   their own windows and their own ImGui contexts, and the loop below routes
   their events to them; anything read off the main window's coordinates has
   to check first or it will read a pop-out's pixels as the game's. Events
   that name no window (quit, drops, gamepad) are the application's and count
   as the main window's. */
static bool eventBelongsToMainWindow(const SDL_Event *ev) {
    SDL_WindowID id = s_window ? SDL_GetWindowID(s_window) : 0;
    if (id == 0) return false;
    switch (ev->type) {
        case SDL_EVENT_MOUSE_MOTION:      return ev->motion.windowID == id;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:   return ev->button.windowID == id;
        case SDL_EVENT_MOUSE_WHEEL:       return ev->wheel.windowID  == id;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:            return ev->key.windowID    == id;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
                                          return ev->window.windowID == id;
        default:                          return true;
    }
}

/* True while the tick core samples the keys (client_frontend_tick.c): a
   running game with no brain driving, past the lobby and countdown, which
   return before inputGetKeys. A tap queued outside this would replay as a
   nudge once sampling resumed. */
static bool turnTapsAccepted(ClientSim *cs) {
    if (cs == nullptr || !clientSimIsRunning(cs) || luaBrainIsRunning()) {
        return false;
    }
    netStatus ns = clientSimGetNetStatus(cs);
    return ns != netLobby && ns != netLobbyCountdown;
}

/* Does a text box in the game window hold the caret? Read from the game
   window's own context as its last frame left it (WantTextInputNextFrame, as
   dropStrayTextInput reads it): the events are handled before the next
   NewFrame refreshes io.WantTextInput. */
static bool mainWindowTyping(void) {
    return s_mainImguiCtx != nullptr &&
           s_mainImguiCtx->WantTextInputNextFrame == 1;
}

/* The key the last in-game Key Setup capture took, while it is still down. */
static SDL_Scancode s_keySetupHeldKey = SDL_SCANCODE_UNKNOWN;

/* Key Setup's in-game key capture. Returns true when the event belongs to
   the dialog and nothing else, ImGui included, is to see it.

   It has to come ahead of ImGui. Behind it, ImGui saw the press as well,
   and Space and Enter are ImGui's keys for pressing the item with keyboard
   focus -- the row's Change button the player has just used -- so binding
   either one re-armed the row at once, and every press after that bound it
   and re-armed it again. The main menu's Key Setup runs its own loop and
   already captured first, which is why only the in-game one looped.

   The capture ends on the press, so the same key's auto-repeats and its
   release are dropped too until it comes up: ImGui never saw it go down,
   and the first repeat would reach it as a fresh press and re-arm the row
   after the repeat delay. A non-repeat press of that key means its release
   went by unseen, so it ends the hold and is treated as a new key.

   Only a fresh press is taken as the binding. A repeat that arrives while a
   row is armed is the key that armed it -- Space or Enter held on a Change
   button reached through keyboard navigation -- and ImGui saw that key go
   down, so its release has to reach ImGui: taking the repeat would hold the
   release back and leave the key down in ImGui, and the next press would not
   count as one. The repeat is dropped instead, so it does not move the nav
   cursor either. */
static bool keySetupTakesKeyEvent(const SDL_Event *ev) {
    if (ev->type != SDL_EVENT_KEY_DOWN && ev->type != SDL_EVENT_KEY_UP) {
        return false;
    }
    if (s_keySetupHeldKey != SDL_SCANCODE_UNKNOWN &&
        ev->key.scancode == s_keySetupHeldKey) {
        if (ev->type == SDL_EVENT_KEY_UP) {
            s_keySetupHeldKey = SDL_SCANCODE_UNKNOWN;
            return true;
        }
        if (ev->key.repeat) {
            return true;
        }
        s_keySetupHeldKey = SDL_SCANCODE_UNKNOWN;
    }
    if (ev->type == SDL_EVENT_KEY_DOWN &&
        imguiKeySetupIsCapturingInGameKey() &&
        ev->key.windowID == SDL_GetWindowID(s_window)) {
        if (ev->key.repeat) {
            return true;
        }
        imguiKeySetupHandleInGameScancode((int)ev->key.scancode);
        s_keySetupHeldKey = ev->key.scancode;
        return true;
    }
    return false;
}

void sdl3ImguiProcessEvents(ClientSim *cs) {
    if (!s_window) return;
#if defined(__APPLE__) && !TARGET_OS_IOS
    mac_menubar_set_clientsim(cs);
#endif
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        SDL_Event rawEv = ev;
        /* Convert mouse/touch coordinates from window space to the
           renderer's logical presentation coordinate space so ImGui
           coordinates match the overridden DisplaySize. */
        if (s_renderer) {
            SDL_ConvertEventToRenderCoordinates(s_renderer, &ev);
        }
        /* Track which input device the player most recently used so
         * tutorial dialogs can pick keyboard vs gamepad glyphs.  Sits
         * here because every poll iteration runs this exactly once,
         * before any subsystem-specific continue/break, regardless of
         * whether the event is later swallowed by ImGui, a popup or the
         * ping pie below. */
        inputSourceUpdate(&ev);
        /* Touch or not, for the touch controls on the classic screen. */
        inputTouchNoteInput(&rawEv);

        /* Where the classic screen offers touch controls, the mouse press SDL
           makes from a finger that lands on a control is not a click on the
           game or a dialog, and nor is anything that finger's mouse does until
           it lifts. SDL sends it ahead of the finger event, so the position is
           the test. The controls' places are laid out while they are hidden
           too, so the touch that brings them back is not a click either. The
           touch layout has no such click to drop: its touch handling is the
           finger events below. */
        if (!uiModeIsTablet() && inputTouchClassicControlsOffered() &&
            (((ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
               ev.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
              ev.button.which == SDL_TOUCH_MOUSEID) ||
             (ev.type == SDL_EVENT_MOUSE_MOTION &&
              ev.motion.which == SDL_TOUCH_MOUSEID))) {
            static bool s_touchMouseOnControl = false;
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                inputTouchPointOnControl(ev.button.x, ev.button.y)) {
                s_touchMouseOnControl = true;
            }
            if (s_touchMouseOnControl) {
                if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) s_touchMouseOnControl = false;
                continue;
            }
        }

        /* The smart-ping chord gets first refusal, ahead of ImGui itself.
           It has to: the map overview lays an InvisibleButton over its
           picture to catch a right-drag as a pan, so handing ImGui the press
           first starts a pan, and the capture-flag block further down then
           drops the event before the game handler ever sees it — which is
           exactly why Ctrl+right click did nothing but pan in full-screen map
           mode.
           Running first means io.WantCaptureMouse cannot be consulted, so
           "over the map and not over a panel" is answered from what the
           frame just drawn recorded (pingOverlaySetClassicSurface /
           pingOverlaySetOverviewSurface).
           A pop-out window's own events are not the game's — the overview
           pop-out keeps its pan and opens no pie — so they are held back
           here and left to the pop-out routing below.
           Skipped entirely while Key Setup is learning a chord: the whole
           point of that press is to become the binding, and its capture hook
           sits further down the loop.
           Given the CONVERTED event, not the raw one, unlike the game handler
           at the bottom of the loop: the pie is painted on ImGui's draw list
           and the overview hands it a rect it took from ImGui, so it has to
           work in the renderer's coordinates throughout. The two are the same
           until a logical presentation is set (Deck, Android desktop mode,
           mobile tablet), where the raw event is in the scaled-up window
           pixels outside the logical surface. Which window it came from is
           asked of the raw copy only because the conversion leaves the
           windowID alone either way. */
#if defined(WINBOLO_SCENE3D)
        /* Photo mode has the keys, the pointer, the wheel and the
           controller: neither ImGui nor the game sees any of them, but for
           a key or button let go, which ImGui is told of so nothing it saw
           go down stays held. The window's own events, quitting and the
           pop-outs' events go on as ever. */
        if (s_photo.on && eventBelongsToMainWindow(&rawEv)) {
            Scene3dPhotoEvent route = scene3dPhotoEventRoute(ev.type);
            if (route != SCENE3D_PHOTO_EVENT_PASS) {
                photoTakeEvent(&ev);
                if (route == SCENE3D_PHOTO_EVENT_RELEASE) {
                    ImGui_ImplSDL3_ProcessEvent(&ev);
                }
                continue;
            }
        }
#endif

        if (!imguiKeySetupIsCapturingInGameKey() &&
            eventBelongsToMainWindow(&rawEv) &&
            pingOverlayHandleEvent(cs, &ev)) {
            continue;
        }

        /* Key Setup learning a key: the press is the binding, and not the
           game's or ImGui's. See keySetupTakesKeyEvent. */
        if (keySetupTakesKeyEvent(&ev)) {
            continue;
        }

        ImGui_ImplSDL3_ProcessEvent(&ev);

        /* DEBUG: log touch/mouse events in tablet mode — remove after debugging */
        if (uiModeIsTablet()) {
            if (ev.type == SDL_EVENT_FINGER_DOWN || ev.type == SDL_EVENT_FINGER_UP) {
                WB_LOG_TRACE(WB_LOG_CAT_GUI, "TAP-DBG: FINGER %s x=%.2f y=%.2f",
                        ev.type == SDL_EVENT_FINGER_DOWN ? "DOWN" : "UP",
                        ev.tfinger.x, ev.tfinger.y);
            }
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                WB_LOG_TRACE(WB_LOG_CAT_GUI, "TAP-DBG: MOUSE %s btn=%d x=%.1f y=%.1f which=%u winID=%u",
                        ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? "DOWN" : "UP",
                        ev.button.button, ev.button.x, ev.button.y,
                        ev.button.which, ev.button.windowID);
            }
        }

        /* Note that focus moved, whichever window it moved to or from, and
           decide what it means for the held keys once the queue has drained
           (below the poll loop).  Only the net change over the whole poll
           matters, so the order SDL delivers a hand-off's LOST/GAINED pair
           in — and whether the window flags have settled mid-queue — cannot
           get it wrong.  Sits above the pop-out routing because that block
           consumes a pop-out's own focus events; this is the only place the
           overview gaining or losing focus can be seen.  Consumes nothing:
           every handler further down still runs exactly as before. */
        if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
            ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            s_focusEventThisPoll = true;
        }

        /* Meta/Cmd release — re-sync held keys. macOS does not deliver KEY_UP
           for a non-modifier key that is released while Cmd is held (browsers
           on macOS inherit this), so tapping Cmd mid-turn and letting go of a
           movement key under it leaves that key reading as held in
           SDL_GetKeyboardState, with no focus transition to clear it — the
           tank turns forever with nothing pressed. Take the modifier's own
           release as the cue that any key-ups issued under it were swallowed.
           A player still physically holding a key re-presses it; that beats an
           unbounded spin.  Ahead of the pop-out routing because that block
           swallows the Map Overview's key events, and the overview is a window
           the player drives from — a Cmd release there has to reach this. */
        if (ev.type == SDL_EVENT_KEY_UP &&
            (ev.key.scancode == SDL_SCANCODE_LGUI ||
             ev.key.scancode == SDL_SCANCODE_RGUI)) {
            inputResetHeldKeys();
        }

        /* A display came, went or moved: an OS window left on a display that
           is no longer there is brought back onto the primary one. The map
           overview and the scenario panel pop-outs, which are the pop-outs
           whose place is remembered. Not consumed: the main window's own
           handling further down sees these too. */
        if (ev.type == SDL_EVENT_DISPLAY_ADDED ||
            ev.type == SDL_EVENT_DISPLAY_REMOVED ||
            ev.type == SDL_EVENT_DISPLAY_MOVED) {
            if (s_popMapOverview.open) {
                popOutRescueWindow(s_popMapOverview.window);
            }
            for (int i = 0; i < SCN_POP_OWNERS; i++) {
                PopOutWindow *pw = &s_popScnPanel[i];
                if (!pw->open || !pw->window) continue;
                if (popOutRescueWindow(pw->window)) {
                    ScnPanelView &sv = s_scnViews[i];
                    SDL_GetWindowPosition(pw->window, &sv.popX, &sv.popY);
                    SDL_GetWindowSize(pw->window, &sv.popW, &sv.popH);
                    scnPanelSavePopout(i);
                }
            }
        }

        /* The game window moved to another display, or a display changed its
           mode: the refresh rate may have changed, so the Frame rate choice
           is applied again. On the web, iOS and Android this only stores the
           value it already holds. Not consumed. */
        if ((ev.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED && s_window &&
             ev.window.windowID == SDL_GetWindowID(s_window)) ||
            ev.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED) {
            windowSetFrameRate(frameRate, false);
        }

        /* Route events to pop-out windows — if the event belongs to a
           pop-out, forward it there and skip the rest of the main loop
           so it doesn't reach the game input. */
        {
            bool consumedByPopOut = false;
            for (int i = 0; i < POPOUT_COUNT; i++) {
                PopOutWindow *pw = s_popOuts[i];
                if (!pw->open || !pw->window) continue;

                SDL_WindowID pwID = SDL_GetWindowID(pw->window);
                /* A scenario panel's pop-out, and whose, or -1. */
                const int scnOwner = popOutScnPanelOwner(pw);
                bool isForThisWindow = false;
                switch (ev.type) {
                    /* Only the scenario panel pop-outs take the pointer
                       leaving and coming back: they show their buttons on
                       hover, and without the leave ImGui would think the
                       pointer was still over the last button it crossed.
                       The enter goes too because the ImGui backend pairs
                       them: a leave it has not seen an enter for since is
                       taken as the pointer gone at the next frame, so a
                       leave and an enter in one batch of events would
                       otherwise still cost a frame of hover. */
                    case SDL_EVENT_WINDOW_MOUSE_ENTER:
                    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                        isForThisWindow = (scnOwner >= 0 &&
                                           ev.window.windowID == pwID);
                        break;
                    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    case SDL_EVENT_WINDOW_FOCUS_GAINED:
                    case SDL_EVENT_WINDOW_FOCUS_LOST:
                    case SDL_EVENT_WINDOW_RESIZED:
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                        isForThisWindow = (ev.window.windowID == pwID);
                        break;
                    case SDL_EVENT_KEY_DOWN:
                    case SDL_EVENT_KEY_UP:
                        isForThisWindow = (ev.key.windowID == pwID);
                        break;
                    case SDL_EVENT_TEXT_INPUT:
                        isForThisWindow = (ev.text.windowID == pwID);
                        break;
                    case SDL_EVENT_TEXT_EDITING:
                        isForThisWindow = (ev.edit.windowID == pwID);
                        break;
                    case SDL_EVENT_MOUSE_MOTION:
                    case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    case SDL_EVENT_MOUSE_BUTTON_UP:
                    case SDL_EVENT_MOUSE_WHEEL:
                        isForThisWindow = (ev.motion.windowID == pwID);
                        break;
                    default:
                        break;
                }

                if (isForThisWindow) {
                    ImGuiContext *savedCtx = ImGui::GetCurrentContext();
                    ImGui::SetCurrentContext(pw->imguiCtx);
                    ImGui_ImplSDL3_ProcessEvent(&ev);
                    bool popWantsKeys = ImGui::GetIO().WantTextInput;
                    ImGui::SetCurrentContext(savedCtx);
                    consumedByPopOut = true;

                    /* Tap-style key actions from the Map Overview pop-out.
                       Tank View is the only one that travels by event rather
                       than by polling, and this block swallows this window's
                       key events, so it was the one view key that did nothing
                       from the overview while Pill, Base and Allied View all
                       worked — those are polled in itemViewInputStep, and
                       SDL_GetKeyboardState does not care which window has
                       focus.

                       The overview is a window the player drives the game
                       from: input.c's appHasFocus names this same pair, which
                       is why the polled keys work here at all. So the event
                       path has to name it too, and it does it here rather than
                       at the dispatch further down, which this consume never
                       reaches. Key Setup learning a chord is skipped for the
                       reason the main window's site is placed after its
                       capture hook: that press is meant to become the binding,
                       not to fire the action it is being bound to. */
                    if (pw == &s_popMapOverview &&
                        ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
                        !popWantsKeys && !imguiKeySetupIsCapturingInGameKey()) {
                        windowKeyPressed(cs, (int)ev.key.scancode);
                    }

                    /* The same goes for the event-driven key state: a press
                       and release that both land here between two samples is
                       invisible to the poll, so the overview forwards them as
                       the main window does at its own site further down. The
                       release always goes through, so the tracked physical
                       state cannot stick down when a press made in the main
                       window is let go over the overview. Every key goes
                       through, not only the turn keys: inputButtonInput also
                       tracks the mine key by event, so this is what lets a
                       mine be laid while the overview has focus and stops a
                       mine key released over the overview staying down. */
                    if (pw == &s_popMapOverview &&
                        (ev.type == SDL_EVENT_KEY_DOWN ||
                         ev.type == SDL_EVENT_KEY_UP)) {
                        keyItems ki;
                        windowGetKeys(&ki);
                        inputButtonInput(&ki, ev.key.scancode,
                                         ev.type == SDL_EVENT_KEY_DOWN,
                                         ev.key.repeat,
                                         turnTapsAccepted(cs) && !popWantsKeys &&
                                             !imguiKeySetupIsCapturingInGameKey());
                    }

                    /* Track the current size of a resizable pop-out. The main
                       window's resize handler further down only ever looks at
                       s_window, so this is the only place a pop-out learns it
                       changed size. RESIZED carries the logical size, the same
                       units popOutCreate was given; PIXEL_SIZE_CHANGED carries
                       backing-store pixels and would disagree on a HiDPI
                       display, so only RESIZED is recorded. */
                    if (ev.type == SDL_EVENT_WINDOW_RESIZED &&
                        ev.window.data1 > 0 && ev.window.data2 > 0) {
                        pw->width  = ev.window.data1;
                        pw->height = ev.window.data2;
                        /* The size the window manager gave a full screen or
                           zoomed pop-out is not the size the player chose,
                           and writing it down brings the window back filling
                           the display with its title bar under the menu bar.
                           The main window guards its own geometry the same
                           way in the resize handler further down. The live
                           surface size above still tracks either way: the
                           window really is that big now. */
                        if (pw == &s_popMapOverview &&
                            !popOutGeometryIsOsManaged(pw)) {
                            gameFrontOverviewW = pw->width;
                            gameFrontOverviewH = pw->height;
                            gameFrontSaveWindowSettings();
                        } else if (scnOwner >= 0 &&
                                   !popOutGeometryIsOsManaged(pw)) {
                            s_scnViews[scnOwner].popW = pw->width;
                            s_scnViews[scnOwner].popH = pw->height;
                            scnPanelSavePopout(scnOwner);
                        }
                    }

                    /* A scenario panel's pop-out never keeps keyboard focus:
                       input.c steers the tank only while the game window or
                       the map overview has it. It is created unfocusable and
                       shown without activation, so this is the fallback for
                       a platform that hands it focus anyway. */
                    if (scnOwner >= 0 &&
                        ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED &&
                        s_window != nullptr) {
                        SDL_RaiseWindow(s_window);
                    }
                }

                /* Handled out here rather than in the switch above because
                   the switch decides which events a pop-out consumes, and a
                   move is not one of them: adding it would have all five
                   pop-outs swallow SDL_EVENT_WINDOW_MOVED and skip
                   sdl3DrawHandleEvent, which needs to see the main window
                   move. Only the overview remembers where it was put. */
                if (ev.type == SDL_EVENT_WINDOW_MOVED &&
                    ev.window.windowID == pwID && pw == &s_popMapOverview &&
                    !popOutGeometryIsOsManaged(pw)) {
                    gameFrontOverviewX = ev.window.data1;
                    gameFrontOverviewY = ev.window.data2;
                    gameFrontSaveWindowSettings();
                }
                if (ev.type == SDL_EVENT_WINDOW_MOVED &&
                    ev.window.windowID == pwID && scnOwner >= 0 &&
                    !popOutGeometryIsOsManaged(pw)) {
                    s_scnViews[scnOwner].popX = ev.window.data1;
                    s_scnViews[scnOwner].popY = ev.window.data2;
                    scnPanelSavePopout(scnOwner);
                }

                /* Out here with the move above, and for the same reason: the
                   main window's own full screen tracking further down has to
                   see these too. Coming back out is where the player's rect
                   is re-read from the window. The resize and move that arrive
                   during a full screen transition can land before the window
                   flags admit to it, so a display-sized rect can still slip
                   past the guard above; taking the real windowed geometry
                   here puts it right. */
                if (ev.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN &&
                    ev.window.windowID == pwID && pw == &s_popMapOverview) {
                    int px = 0, py = 0, pww = 0, pwh = 0;
                    SDL_GetWindowSize(pw->window, &pww, &pwh);
                    SDL_GetWindowPosition(pw->window, &px, &py);
                    if (pww > 0 && pwh > 0) {
                        pw->width  = pww;
                        pw->height = pwh;
                        gameFrontOverviewW = pww;
                        gameFrontOverviewH = pwh;
                        gameFrontOverviewX = px;
                        gameFrontOverviewY = py;
                        gameFrontSaveWindowSettings();
                    }
                }
                if (ev.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN &&
                    ev.window.windowID == pwID && scnOwner >= 0) {
                    int px = 0, py = 0, pww = 0, pwh = 0;
                    SDL_GetWindowSize(pw->window, &pww, &pwh);
                    SDL_GetWindowPosition(pw->window, &px, &py);
                    if (pww > 0 && pwh > 0) {
                        ScnPanelView &sv = s_scnViews[scnOwner];
                        pw->width  = pww;
                        pw->height = pwh;
                        sv.popW = pww;
                        sv.popH = pwh;
                        sv.popX = px;
                        sv.popY = py;
                        scnPanelSavePopout(scnOwner);
                    }
                }

                if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && ev.window.windowID == pwID) {
                    /* Closing a scenario panel's OS window puts the panel
                       back in the game window: the same as its Pop in. */
                    if (scnOwner >= 0) scnPanelPopIn(scnOwner);
                    else if (pw == &s_popMapOverview) mapOverviewClose();
                    else popOutHide(pw);
                    consumedByPopOut = true;
                }

                /* Escape closes a focused pop-out, matching the Escape ladder
                   the tablet panels use. Without it the close box is the only
                   way out, and on macOS that leaves no keyboard path at all —
                   there is no Cmd+W item in the native menu. The event was
                   already forwarded above, so ImGui has deactivated any live
                   InputText before the window goes away. */
                if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
                    ev.key.windowID == pwID && scnOwner < 0 &&
                    ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                    if (pw == &s_popMapOverview) mapOverviewClose();
                    else popOutHide(pw);
                    consumedByPopOut = true;
                }
            }
            if (consumedByPopOut) continue;
        }

        /* Route finger events to touch input system in tablet mode.
           Use the raw (unconverted) event since inputTouchProcessEvent
           expects normalized tfinger coords multiplied by the target size.
           Use logical presentation size so coordinates match the game
           viewport bounds (same approach as winbolo_ios.m).
           When a dialog/panel is open, only pass finger-up events so that
           active joystick/button state gets properly released, but don't
           start new joystick/button interactions behind the overlay. */
        /* The classic screen's touch controls take the same events. A
           cancel (the OS taking the touch away) releases like a lift. */
        if ((uiModeIsTablet() || inputTouchClassicControlsOffered()) &&
            (rawEv.type == SDL_EVENT_FINGER_DOWN ||
             rawEv.type == SDL_EVENT_FINGER_UP ||
             rawEv.type == SDL_EVENT_FINGER_MOTION ||
             rawEv.type == SDL_EVENT_FINGER_CANCELED)) {
            bool dialogOpen = sdl3ImguiIsDialogOpen();
            if (!dialogOpen || rawEv.type == SDL_EVENT_FINGER_UP ||
                rawEv.type == SDL_EVENT_FINGER_CANCELED) {
                int tw = 0, th = 0;
                SDL_RendererLogicalPresentation logMode;
                SDL_GetRenderLogicalPresentation(s_renderer, &tw, &th, &logMode);
                if (tw <= 0 || th <= 0) SDL_GetWindowSize(s_window, &tw, &th);
                inputTouchProcessEvent(&rawEv, tw, th);
            }
        }

        /* Window focus — mute sound when backgroundSound is off.
           Don't mute if focus moved to one of our own windows (main or pop-out). */
        if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            /* Retract any open menu-bar dropdown so it isn't left hanging open
               when the user tabs away to another window. */
            s_closeMenuPopups = true;
            if (soundEffects && !backgroundSound) {
                SDL_Window *focused = SDL_GetKeyboardFocus();
                bool focusedIsOurs = (focused == s_window);
                if (!focusedIsOurs) {
                    for (int i = 0; i < POPOUT_COUNT; i++) {
                        if (s_popOuts[i]->window && s_popOuts[i]->window == focused) { focusedIsOurs = true; break; }
                    }
                }
                if (!focusedIsOurs) soundSetMuted(true);
            }
            continue;
        }
        if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
            if (soundEffects) {
                soundSetMuted(false);
            }
            continue;
        }

        /* Suspend / resume — Steam Deck Verified requirement.  Fires on
           sleep, home-button overlay, and other backgrounding.  In a
           network game, resume drops back to menu via the standard
           "you have been disconnected" flow.  In single-player it just
           resets the catchup-loop wallclock baseline. */
        if (ev.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
            windowSuspendBackground(cs);
            continue;
        }
        if (ev.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
            windowResumeForeground(cs);
            continue;
        }

        /* Cmd+key shortcuts (non-macOS — macOS routes these through NSMenu in
           mac_menubar.mm). iOS takes them here, for an iPad with a keyboard:
           KMOD_PRIMARY is Cmd on Apple, as an iPad keyboard expects and as
           the menus' "Cmd+" labels already say. */
#if !defined(__APPLE__) || TARGET_OS_IOS
        if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
            ev.key.windowID == SDL_GetWindowID(s_window) &&
            (ev.key.mod & KMOD_PRIMARY) != 0) {
            /* Set by every case below that acts; cleared by default, so the
               tail can tell a shortcut that ran from a chord this switch has
               nothing for. */
            bool shortcutTook = true;
            switch (ev.key.scancode) {
            case SDL_SCANCODE_M:
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
                if (!uiModeIsTablet()) {
                    /* Via sdl3ImguiSendMsgShortcut rather than straight to
                       sendMsgPopOutShow: it picks the pop-out, the in-window
                       panel or the controller modal. The pop-out is a
                       separate OS window that receives no controller input,
                       so on a Deck — where the virtual pad reports as
                       keyboard and can reach this shortcut — opening it
                       directly would leave a pad user with a window they
                       cannot close. */
                    sdl3ImguiSendMsgShortcut();
                } else {
#endif
                    /* Never a toggle — an already-open panel is raised to the
                       front of the ImGui stack and refocused (SetWindowFocus
                       in renderSendMsgContent) instead of being hidden. */
                    s_showSendMsg       = true;
                    s_sendMsgFocusInput = true;
                    s_closeMenuPopups   = true;
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
                }
#endif
                break;
            case SDL_SCANCODE_K:
                sdl3ImguiShowKeySetup();
                break;
            case SDL_SCANCODE_COMMA:
                /* Ctrl+, opens Settings, the shortcut most desktop apps use,
                   or brings it forward. Not while a text box has the caret
                   (key setup's capture has taken its keys before this). */
                if (settingsShortcutMatches(true, ev.key.mod, ev.key.repeat,
                                            mainWindowTyping(),
                                            imguiKeySetupIsCapturingInGameKey())) {
                    sdl3ImguiOpenSettings();
                } else {
                    shortcutTook = false;
                }
                break;
            case SDL_SCANCODE_S:
                windowSaveMap(cs);
                break;
            case SDL_SCANCODE_G:
                /* Shift+G is the WinBolo menu's Pause Game item: it pauses or
                   resumes the game wherever that item is shown, and does
                   nothing while the item is greyed. Where the item is not
                   shown it stays the gunsight toggle, as it was before. This
                   switch runs whether or not the game is paused, so the same
                   keys resume it. */
                if (ev.key.mod & SDL_KMOD_SHIFT) {
                    const ClientPauseControl pc = pauseControlNow(cs);
                    if (pc.state != CLIENT_PAUSE_CONTROL_HIDDEN) pauseControlAct(cs, pc);
                    else                                         windowShowGunsight_toggle(cs);
                } else {
                    windowShowGunsight_toggle(cs);
                }
                break;
            case SDL_SCANCODE_A:
                windowAutomaticScrolling_toggle(cs);
                break;
            case SDL_SCANCODE_1:
                windowSetTankLabelLen(cs, lblNone);
                break;
            case SDL_SCANCODE_2:
                windowSetTankLabelLen(cs, lblShort);
                break;
            case SDL_SCANCODE_3:
                windowSetTankLabelLen(cs, lblLong);
                break;
            case SDL_SCANCODE_P:
                /* This switch gates on KMOD_PRIMARY only, so the shift-modified
                   form has to be separated here rather than by its own case. */
                if (ev.key.mod & SDL_KMOD_SHIFT) sdl3ImguiShowPlayersPanel(true);
                else                             windowShowPillLabels_toggle(cs);
                break;
            case SDL_SCANCODE_B:
                windowShowBaseLabels_toggle(cs);
                break;
            case SDL_SCANCODE_R:
                clientSimRequestAllianceSelected(cs);
                break;
            case SDL_SCANCODE_O:
                /* Same running-game condition as the File menu item. */
#if BOLO_MOBILE
                /* No pop-out on iOS: the overview there is the in-window one,
                   as the File menu offers it. */
                if (cs != nullptr && clientSimIsRunning(cs))
                    sdl3ImguiShowOverviewInWindow(!sdl3ImguiIsOverviewInWindowOpen());
#else
                if (cs != nullptr && clientSimIsRunning(cs)) sdl3ImguiShowMapOverview(true);
#endif
                break;
            default:
                shortcutTook = false;
                break;
            }
            if (shortcutTook) {
                /* The letter is bound in the game as well, and on the defaults
                   four of them are: M is Base View, S turns left, G is Pill
                   View and 1/2/3 are the quick builds. Dropping this event is
                   not enough on its own — a binding is not read from the event
                   but polled out of SDL's keyboard state, where the letter is
                   still down — so the key is marked and reads as up to the
                   game until the player lets go of it. */
                inputSwallowKeyUntilRelease((int)ev.key.scancode);
                continue;
            }
        }
#endif

        /* Mouse half of the Key Setup modal's smart-ping chord capture: a
         * ping binding can be a mouse button, and the scancode hook below
         * cannot carry one. Before that hook so the two arms read in the
         * order the player uses them.
         *
         * The hook refuses a press made on an ImGui widget, and that press
         * then falls through — it has already been handed to ImGui above, so
         * the Cancel or Change button under it does its job. A press the hook
         * does take was over the map or over nothing, where ImGui had no item
         * to give it to, and taking it also disarms the row, so the matching
         * release is not intercepted either: ImGui sees the pair. Whichever
         * way it goes, the capture-flag block below drops the click before the
         * game — the modal is up, so it wants the mouse. */
        if (imguiKeySetupIsCapturingInGamePing() &&
            ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
            imguiKeySetupHandleInGamePingMouse((int)ev.button.button)) {
            continue;
        }

        /* Alt+Enter is the full screen key, the way it is everywhere else.
         * Which of the two toggles that is lives in sdl3ImguiToggleFullScreen,
         * shared with the macOS Window menu item. Read here rather than
         * through the bindings because it is a window command, not a game
         * action: it is not in keyItems, so no binding can shadow it and it
         * works while an ImGui panel has the keyboard. After the Key Setup
         * capture above, so a player binding a key to Alt or Enter still gets
         * the keystroke. */
        if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
            ev.key.windowID == SDL_GetWindowID(s_window) &&
            (ev.key.mod & SDL_KMOD_ALT) != 0 &&
            (ev.key.scancode == SDL_SCANCODE_RETURN ||
             ev.key.scancode == SDL_SCANCODE_KP_ENTER)) {
            sdl3ImguiToggleFullScreen(cs);
            continue;
        }

        /* Controller-tab binding capture for the in-game Key Setup popup.
         * While a controller row is armed, route a gamepad button-down or a
         * trigger crossing its threshold into the dialog; Escape cancels.
         * State lives in imgui_keysetup.cpp (mirrors the scancode path). */
        if (imguiKeySetupIsCapturingInGamePad()) {
            if (ev.type == SDL_EVENT_KEY_DOWN &&
                ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                imguiKeySetupCancelInGamePad();
                continue;
            }
            if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                imguiKeySetupHandleInGamePadButton((int)ev.gbutton.button);
                continue;
            }
            if (ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
                (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
                 ev.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) &&
                ev.gaxis.value > 16384 /* ~0.5 of 32767 */) {
                imguiKeySetupHandleInGamePadTrigger((int)ev.gaxis.axis);
                continue;
            }
        }

        /* Esc on the keyboard also cancels gamepad capture mode. */
        if (s_keySetupGamepadWaitingAction != (int)GP_ACT_COUNT &&
            ev.type == SDL_EVENT_KEY_DOWN &&
            ev.key.windowID == SDL_GetWindowID(s_window) &&
            ev.key.scancode == SDL_SCANCODE_ESCAPE) {
            s_keySetupGamepadWaitingAction = (int)GP_ACT_COUNT;
            continue;
        }

        /* Forward key events for mine tracking and short turn-tap capture.
         * Must happen before the ImGui swallow so key-up events are never lost.
         * A tap is only accepted while the tick core samples the keys: in the
         * lobby and countdown it returns before inputGetKeys, so a tap queued
         * there would replay as a nudge once the game started. */
        if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) {
            keyItems ki;
            windowGetKeys(&ki);
            inputButtonInput(&ki, ev.key.scancode, (ev.type == SDL_EVENT_KEY_DOWN),
                             ev.key.repeat, turnTapsAccepted(cs));
        }

        /* Gamepad capture for the Key Setup modal — intercept button-down
         * events and trigger axis cross-edges before the game / input
         * module sees them.  Stick axes are silently ignored: capture
         * stays open until a button or trigger arrives.  Esc cancels
         * the capture (handled in the keyboard intercept above). */
        if (s_keySetupGamepadWaitingAction != (int)GP_ACT_COUNT) {
            int           idx     = s_keySetupGamepadWaitingAction;
            GamepadBinding *target = (s_keySetupGamepadWaitingSlot == GP_SLOT_SECONDARY)
                                       ? &s_keySetupGamepadBindings.b[idx].sec
                                       : &s_keySetupGamepadBindings.b[idx].pri;
            if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                target->kind = GP_BIND_BUTTON;
                target->code = (int)ev.gbutton.button;
                s_keySetupGamepadWaitingAction = (int)GP_ACT_COUNT;
                continue;
            }
            if (ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                SDL_GamepadAxis axis = (SDL_GamepadAxis)ev.gaxis.axis;
                if (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
                    axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
                    int slot = (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) ? 0 : 1;
                    float v = (float)ev.gaxis.value * (1.0f / 32767.0f);
                    if (v <= 0.5f) {
                        /* Trigger released — arm so the next press counts. */
                        s_keySetupTrigArmed[slot] = true;
                    } else if (s_keySetupTrigArmed[slot]) {
                        target->kind = GP_BIND_TRIGGER;
                        target->code = (int)axis;
                        s_keySetupGamepadWaitingAction = (int)GP_ACT_COUNT;
                    }
                    continue;
                }
                /* Stick axis: ignore (do not consume — let game/UI keep its state). */
            }
        }

        /* Route gamepad connect/disconnect, button events, and trigger
         * axis events to the gamepad input module.  Stick axes are
         * still polled via SDL_GetGamepadAxis each frame; only triggers
         * need event delivery for the rebindable edge-action path. */
        if (ev.type == SDL_EVENT_GAMEPAD_ADDED        ||
            ev.type == SDL_EVENT_GAMEPAD_REMOVED      ||
            ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN  ||
            ev.type == SDL_EVENT_GAMEPAD_BUTTON_UP    ||
            ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
            inputGamepadProcessEvent(&ev);
        }

        /* Swallow events ImGui is using so they never reach the game, but
         * gate each device on its own capture flag: keyboard events only when
         * ImGui wants the keyboard, mouse events only when it wants the mouse.
         * Cross-gating these (dropping keyboard whenever the mouse was over a
         * panel) ate event-driven game keys — notably the Tank View key that
         * exits pill view — whenever the cursor merely hovered the menu bar or
         * a vote/alliance overlay. */
        ImGuiIO &io = ImGui::GetIO();
        {
            bool isMouseEvent = (ev.type == SDL_EVENT_MOUSE_MOTION       ||
                                 ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN  ||
                                 ev.type == SDL_EVENT_MOUSE_BUTTON_UP    ||
                                 ev.type == SDL_EVENT_MOUSE_WHEEL);
            bool isKeyEvent   = (ev.type == SDL_EVENT_KEY_DOWN           ||
                                 ev.type == SDL_EVENT_KEY_UP);
            /* Motion and the wheel over a scenario window frame's bar or
               grip, or during its drag, still go on to the game, so its
               screen cursor follows the pointer there as it does over the
               rest of the window. The press and the release stay with the
               bar and the grip (scnFloatOwnsPointer). */
            bool toGame = (ev.type == SDL_EVENT_MOUSE_MOTION ||
                           ev.type == SDL_EVENT_MOUSE_WHEEL) &&
                          scnFloatOwnsPointer();
            if ((isMouseEvent && io.WantCaptureMouse && !toGame) ||
                (isKeyEvent && io.WantCaptureKeyboard)) {
                continue;
            }
        }

        /* Mouse wheel adjusts gunsight range while in-game. Reaches here
         * only when ImGui isn't capturing the mouse (the swallow block
         * above continues out for wheel events over UI panels), and not at
         * all while the smart-ping pie is open — the wheel is under the same
         * hand that is holding the menu, and a nudge while choosing a ping
         * should not also re-range the gun. */
        if (ev.type == SDL_EVENT_MOUSE_WHEEL && !pingOverlayIsMenuOpen() &&
            cs && clientSimGetNetStatus(cs) == netRunning) {
            if (ev.wheel.y > 0.0f) {
                inputBumpGunsight(+1);
            } else if (ev.wheel.y < 0.0f) {
                inputBumpGunsight(-1);
            }
        }

        /* Handle winbolo:// URL opened while app is already running.
           macOS delivers URL scheme activations as SDL_EVENT_DROP_FILE. */
        if (ev.type == SDL_EVENT_DROP_FILE && ev.drop.data) {
            const char *url = ev.drop.data;
            if (strncmp(url, "winbolo://", 10) == 0) {
                WB_LOG_INFO(WB_LOG_CAT_GUI, "[URL] Received winbolo:// link while running: %s", url);
#if defined(__APPLE__) && TARGET_OS_IOS
                /* iOS's drop watch (ios_drops.c) has kept this link for the
                   welcome screen as well. The game handles it here, through
                   the confirmation below or at once, and every way out of the
                   confirmation (Join, Cancel, the close box) ends with it
                   handled, so the kept copy goes now; otherwise the welcome
                   screen would join it a second time. */
                iosDropsForgetLink(url);
#elif defined(__ANDROID__)
                /* The same for Android's kept link (android_drops.c). */
                androidDropsForgetLink(url);
#endif
                if (cs && clientSimGetNetStatus(cs) == netRunning) {
                    /* In-game: show confirmation popup instead of switching immediately */
                    strncpy(s_joinConfirmUrl, url, sizeof(s_joinConfirmUrl) - 1);
                    s_joinConfirmUrl[sizeof(s_joinConfirmUrl) - 1] = '\0';
                    /* Parse address and port for display the way
                       gameFrontSetAddressFromWebLink reads the link when Join
                       is pressed: brackets taken off an IPv6 host, and the
                       host cut at a single ':' the parser kept because the
                       port after it was invalid. */
                    char joinPort[16];
                    s_joinConfirmAddr[0] = '\0';
                    s_joinConfirmPort = 0;
                    if (parseServerAddressPaste(url, s_joinConfirmAddr,
                                                sizeof(s_joinConfirmAddr),
                                                joinPort, sizeof(joinPort))) {
                        char *colon = strchr(s_joinConfirmAddr, ':');
                        if (colon != NULL && strchr(colon + 1, ':') == NULL) {
                            *colon = '\0';
                        }
                        if (joinPort[0] != '\0') {
                            s_joinConfirmPort = atoi(joinPort);
                        }
                    }
                    s_showJoinConfirm = true;
                } else {
                    /* Not in-game: handle directly */
                    char urlCopy[512];
                    strncpy(urlCopy, url, sizeof(urlCopy) - 1);
                    urlCopy[sizeof(urlCopy) - 1] = '\0';
                    gameFrontHandleUrlOpen(urlCopy);
                }
            }
            continue;
        }

#if (defined(__APPLE__) && TARGET_OS_IOS) || defined(__ANDROID__)
        /* iOS and Android end the app with TERMINATING; quit the same way so
           main gets to save the prefs, as the touch layout's own loop does. */
        if (ev.type == SDL_EVENT_TERMINATING) {
            windowSetQuitting();
        }
#endif
        if (ev.type == SDL_EVENT_QUIT) {
            windowSetQuitting();
        }
        /* Main window close button — SDL3 won't send SDL_EVENT_QUIT
           while pop-out windows are still open. */
        if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
            ev.window.windowID == SDL_GetWindowID(s_window)) {
            windowSetQuitting();
        }
        /* The main window can enter or leave full screen without the app
           asking — the green button, Mission Control, a swipe. Track the flag
           from what the window actually did, or it goes on claiming windowed
           while the window is not and the next toggle computes the wrong
           target. Leaving while the full screen map is up ends the mode as
           well: the surface it fills has gone. That goes through
           overviewInWindowChoose, not Set — the player reached for the green
           button themselves, so it is their choice exactly as the menu item
           would have been, and it hands the pop-out back and is remembered
           the same way. The mode test keeps this from re-entering when the
           app asked for the transition itself: by then the mode is already
           off. Skipped on the tablet and the Deck, which are born full screen
           — there the flag is not the player's preference to overwrite. iOS
           too, in either layout: its window is always full screen, and the
           flag there is the touch layout's Full Screen choice, which the
           iPad's desktop layout must not set from its window. */
#if BOLO_MOBILE
        const bool windowOwnsFlag = false;
#else
        const bool windowOwnsFlag = true;
#endif
        if (windowOwnsFlag &&
            (ev.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
             ev.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) &&
            ev.window.windowID == SDL_GetWindowID(s_window) &&
            !uiModeIsTablet() && !uiModeIsSteamDeck()) {
            bool nowFull = (ev.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN);
            /* A window the page sizes keeps the map mode: it never took the browser full screen, so leaving it takes nothing away. */
            bool pageSized = (SDL_GetWindowFlags(s_window) & SDL_WINDOW_FILL_DOCUMENT) != 0;
            if (!nowFull && sdl3DrawIsOverviewInWindow() && !pageSized) {
                overviewInWindowChoose(false);
            } else if (nowFull != (bool)gameFrontFullScreen) {
                gameFrontFullScreen = nowFull;
                gameFrontSaveCurrentPrefs();
            }
        }

        /* Window resized — enforce content aspect ratio (515:325) accounting for menu bar */
        if (ev.type == SDL_EVENT_WINDOW_RESIZED &&
            ev.window.windowID == SDL_GetWindowID(s_window)) {
            /* The window-fit cap on the UI scale may have changed.  Defer the
               actual recompute/atlas rebuild to the safe point before NewFrame;
               applyMainContextUiScale early-outs if the quantised scale held. */
            if (!uiModeIsTablet() && !uiModeIsSteamDeck())
                s_pendingUiScaleRebuild = true;
            /* A fullscreen size is not the player's window size: the
               remembered custom size and position, and the zoom mode
               derived from the width, all have to stay whatever they were
               when the window was last windowed.  Re-deriving the zoom mode
               from a fullscreen surface is worse than a bad saved value —
               it switches to Custom, which calls SDL_SetWindowSize and
               resizes the window out from under the fullscreen map.  The UI
               scale rebuild above still applies: the surface really did
               change size. */
            /* A window the page sizes is never resized by the game, and its size is never saved. */
            if (!(SDL_GetWindowFlags(s_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FILL_DOCUMENT))) {
                if (s_suppressAutoCustom) {
                    /* Programmatic resize from windowZoomChange — don't auto-switch or adjust.
                       Don't clear the flag here - it gets cleared at end of frame after zoom is applied. */
                } else {
                    /* Enforce aspect ratio: adjust height to match width — but not
                       while maximized or fullscreen, where the window must keep the
                       size the OS gave it and the draw side letterboxes the game
                       inside.  Forcing a taller-than-screen height there pushes the
                       title bar off-screen and strands the window with no way to
                       move or restore it. */
                    SDL_WindowFlags wflags = SDL_GetWindowFlags(s_window);
                    bool osManaged =
                        (wflags & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) != 0;
                    int w = ev.window.data1;
                    int h = ev.window.data2;
                    int correctContentH = w * SDL3_SCREEN_H / SDL3_SCREEN_W;
                    int correctH = correctContentH + MENU_BAR_HEIGHT;
                    if (!osManaged && h != correctH) {
                        s_suppressAutoCustom = true;  /* Prevent recursion */
                        SDL_SetWindowSize(s_window, w, correctH);
                    }
                    /* Auto-switch zoom mode based on width — but NOT during modal
                       resize (WM_SIZING loop), we handle that in WM_EXITSIZEMOVE.
                       If width matches a cardinal size, switch to that cardinal mode.
                       Otherwise switch to custom. */
                    if (s_pendingZoom == 255 && !s_inModalResize) {
                        BYTE targetZoom = ZOOM_FACTOR_CUSTOM;
                        if (w == 1 * SDL3_SCREEN_W) targetZoom = ZOOM_FACTOR_NORMAL;
                        else if (w == 2 * SDL3_SCREEN_W) targetZoom = ZOOM_FACTOR_DOUBLE;
                        else if (w == 3 * SDL3_SCREEN_W) targetZoom = ZOOM_FACTOR_TRIPLE;
                        else if (w == 4 * SDL3_SCREEN_W) targetZoom = ZOOM_FACTOR_QUAD;
                        if (zoomFactor != targetZoom) {
                            s_pendingZoom = targetZoom;
                        }
                    }
                    /* Save custom size on USER-initiated resize (not programmatic menu changes).
                       Only save if it's actually a non-cardinal size.
                       Save the CORRECTED size (proper aspect ratio), not actual window size,
                       so maximize (which allows any ratio with gray bars) doesn't save a bad size.
                       Find the largest aspect-correct size that FITS WITHIN the actual window. */
                    if (s_pendingZoom == ZOOM_FACTOR_CUSTOM ||
                        (zoomFactor == ZOOM_FACTOR_CUSTOM && s_pendingZoom == 255)) {
                        int curW, curH, curX, curY;
                        SDL_GetWindowSize(s_window, &curW, &curH);
                        SDL_GetWindowPosition(s_window, &curX, &curY);
                        /* Don't save cardinal sizes as "custom" */
                        bool isCardinal = (curW == 1 * SDL3_SCREEN_W || curW == 2 * SDL3_SCREEN_W ||
                                           curW == 3 * SDL3_SCREEN_W || curW == 4 * SDL3_SCREEN_W);
                        if (!isCardinal) {
                            int saveW, saveH, saveX, saveY;
                            windowComputeAspectCorrectSize(curW, curH, curX, curY, &saveW, &saveH, &saveX, &saveY);
                            windowSetCustomSize(saveW, saveH);
                            windowSetSavedPosition(saveX, saveY);
                        }
                    }
                }
                /* Save position on resize too (window may have been repositioned) - but only if
                   we didn't already save a corrected position above */
                if (s_pendingZoom != ZOOM_FACTOR_CUSTOM &&
                    !(zoomFactor == ZOOM_FACTOR_CUSTOM && s_pendingZoom == 255)) {
                    windowSaveCurrentPosition();
                }
                gameFrontSaveWindowSettings();
            }
        }
        /* Window moved — save position */
        if (ev.type == SDL_EVENT_WINDOW_MOVED &&
            ev.window.windowID == SDL_GetWindowID(s_window)) {
            /* A fullscreen window's position is the display's, not the
               player's, so the remembered position has to survive going
               fullscreen and coming back. */
            if (!(SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN)) {
                windowSaveCurrentPosition();
                gameFrontSaveWindowSettings();
            }
        }

        /* Dispatch tap-style key actions (pill view, tank view) that are
         * not handled by the polling-based inputGetKeys(). */
        if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
            ev.key.windowID == SDL_GetWindowID(s_window)) {
            windowKeyPressed(cs, (int)ev.key.scancode);

            /* The pause key, read from the event rather than from the game
               tick: no game ticks run while the game is paused, and the
               same key has to resume it. Reached only when ImGui does not
               want the keyboard (no text box has the caret and no modal is
               open) and key setup is not waiting for a key, both tested
               above.

               Ctrl/Cmd+Shift+G is the Pause Game menu item's shortcut, which
               toggles the pause itself: the shortcut switch above takes it
               before here, and on macOS, where that switch is not built, SDL
               passes the key press here first and then to the native menu
               bar's item. So a pause key bound to G leaves that press alone,
               or the one press would pause and resume. */
            keyItems ki;
            windowGetKeys(&ki);
            const bool pauseGameShortcut = ev.key.scancode == SDL_SCANCODE_G &&
                                           (ev.key.mod & KMOD_PRIMARY) != 0 &&
                                           (ev.key.mod & SDL_KMOD_SHIFT) != 0;
            if (ki.kiPause != 0 && (int)ev.key.scancode == ki.kiPause &&
                !pauseGameShortcut) {
                pauseControlAct(cs, pauseControlNow(cs));
            }
#if defined(WINBOLO_FRAME_GRAPH)
            /* The frame-time graph's key, read here for the pause key's
               reason: it works while the game is paused. */
            if (ki.kiFrameGraph != 0 &&
                (int)ev.key.scancode == ki.kiFrameGraph) {
                frameGraphSetShown(!frameGraphShown());
            }
#endif
        }

        /* Pass RAW event to game handler - it does its own coordinate transform
           using SDL_GetRenderLogicalPresentationRect for resizable window support */
        sdl3DrawHandleEvent(cs, &rawEv);
    }

    /* Held-key / latched edge state is dropped when the windows the player
     * drives from gain or lose focus as a set, and kept when focus merely
     * moves between them.  The game polls SDL_GetKeyboardState, so a movement
     * key released while another application had focus (or while typing in
     * the Send Message pop-out, which steals focus without SDL clearing the
     * keyboard) would otherwise read as still held and spin the tank once
     * focus came back; clearing on the way back in as well means a key still
     * physically down from before never drives the tank until re-pressed.
     * Judged here, after the queue has drained, so a hand-off's LOST and
     * GAINED cancel out instead of firing a reset in between. */
    if (s_focusEventThisPoll) {
        s_focusEventThisPoll = false;
        bool hasFocus = sdl3ImguiGameInputWindowHasFocus();
        if (hasFocus != s_gameInputHadFocus) {
            inputResetHeldKeys();
        }
        s_gameInputHadFocus = hasFocus;
    }
}

void sdl3ImguiForwardEvent(const void *event) {
    if (event) {
        ImGui_ImplSDL3_ProcessEvent((const SDL_Event *)event);
    }
}

bool sdl3ImguiWantCaptureMouse(void) {
    return ImGui::GetIO().WantCaptureMouse;
}

/* Whether ImGui wants the mouse only because of a scenario window frame's
   bar or grip (scnFloatPointerToGame): the window under the pointer is a
   frame window and ImGui is dragging nothing, or the item ImGui is dragging
   is in one. Between frames, so HoveredWindow and ActiveId are from the
   frame on screen. In the main context only: a pop-out has its own
   context, and its windows are not frame windows. */
static bool scnFloatOwnsPointer(void) {
    ImGuiContext *g = s_mainImguiCtx;
    if (g == nullptr) return false;
    auto isFrame = [g](const ImGuiWindow *w) {
        if (w == nullptr) return false;
        const ImGuiID id = w->RootWindow ? w->RootWindow->ID : w->ID;
        for (int i = 0; i < SCN_POP_OWNERS; i++) {
            if (s_scnFloatSeen[i].id == id &&
                s_scnFloatSeen[i].frame >= g->FrameCount - 1) {
                return true;
            }
        }
        return false;
    };
    return scnFloatPointerToGame(isFrame(g->HoveredWindow), g->ActiveId != 0,
                                 isFrame(g->ActiveIdWindow));
}

/* Whether a wheel event belongs to ImGui and not to the game: the wheel
   over a scenario window frame's bar or grip goes to the game. Used by the
   web build's own wheel bridge (wbWasmWheel). */
bool sdl3ImguiWheelCapturedByUi(void) {
    return ImGui::GetIO().WantCaptureMouse && !scnFloatOwnsPointer();
}

/* Whether the pointer, where it is now, is over an ImGui window on screen.
 * WantCaptureMouse is only worked out in NewFrame, so between frames it
 * still describes where the pointer was then: the first frame the pointer
 * is over a vote or alliance overlay, it says no. This asks the hover half
 * of the question NewFrame is about to ask, with the pointer as it is now.
 *
 * The same hit test as ImGui::FindHoveredWindowEx, but against Active
 * rather than WasActive: NewFrame copies one into the other before it
 * tests, so between frames Active is the frame on screen, and WasActive the
 * one before it — which would miss a window that has just appeared. */
bool sdl3ImguiMouseOverWindow(void) {
    /* The main window's context — the one whose windows lie over the map —
       whichever happens to be current. */
    ImGuiContext *g = s_mainImguiCtx;
    if (g == nullptr || s_renderer == nullptr) return false;
    float x = 0.0f, y = 0.0f;
    SDL_GetMouseState(&x, &y);
    /* Into the space the event loop hands ImGui its mouse in. */
    SDL_RenderCoordinatesFromWindow(s_renderer, x, y, &x, &y);
    const ImVec2 pos(x, y);
    const ImVec2 pad = ImMax(g->Style.TouchExtraPadding,
                             ImVec2(g->Style.WindowBorderHoverPadding, g->Style.WindowBorderHoverPadding));
    for (int i = g->Windows.Size - 1; i >= 0; i--) {
        ImGuiWindow *window = g->Windows[i];
        if (!window->Active || window->Hidden) continue;
        if (window->Flags & ImGuiWindowFlags_NoMouseInputs) continue;
        if (!window->OuterRectClipped.ContainsWithPad(pos, pad)) continue;
        if (window->HitTestHoleSize.x != 0) {
            float hx = window->Pos.x + (float)window->HitTestHoleOffset.x;
            float hy = window->Pos.y + (float)window->HitTestHoleOffset.y;
            ImRect hole(hx, hy, hx + (float)window->HitTestHoleSize.x, hy + (float)window->HitTestHoleSize.y);
            if (hole.Contains(pos)) continue;
        }
        return true;
    }
    return false;
}

bool sdl3ImguiIsDialogOpen(void) {
    ImGuiContext *g = ImGui::GetCurrentContext();
    return s_showSysInfo || s_showNetInfo || s_showGameInfo ||
           s_showSendMsg || s_showPlayersPanel || s_showSettings ||
           s_brainSettingsOpen || s_allianceVisible ||
           (g && g->OpenPopupStack.Size > 0);
}

/* True whenever any in-game popup modal is on screen.  When one of
   these is up the player is navigating UI, not driving the tank —
   so Steam Input must run Menu set even though clientSimIsInLobby(cs) is
   false.  Add new popups here as they're introduced. */
static bool any_popup_modal_open(void) {
    /* Any open ImGui popup modal (e.g. the in-game Key Setup popup, whose
       open-state isn't exposed separately) means the player is navigating UI,
       so run the Menu action set — this is what makes the left-stick menu nav
       work inside those popups, not just the D-pad. */
    ImGuiContext *g = ImGui::GetCurrentContext();
    if (g && g->OpenPopupStack.Size > 0)
        return true;
    return deckPauseIsOpen() ||
           tutorialOverlayIsOpen() ||
           quickChatIsOpen() ||
           s_showSendMsg ||
           s_showPlayersPanel ||
           s_showSettings;
}

/* Steam Input action-set follower.  Menu set wins on no-cs / lobby /
   any-popup-open; InGame set otherwise.  Helper module owns the
   idempotent activation. */
static void update_steam_input_action_set(ClientSim *cs) {
    bool wantMenu = !cs || clientSimIsInLobby(cs) || any_popup_modal_open();
    if (wantMenu) imguiSteamNavActivateMenuSet();
    else          imguiSteamNavActivateGameSet();
}

#ifdef __APPLE__
/* Build a fresh MacMenuState from current globals + display geometry.
 * Fit1x..fit4x mirror the in-window Window Size enable-gating arithmetic
 * at line ~2038 above; the device-label format mirrors the in-window
 * snprintf at line ~2099. */
static void populateMacMenuState(MacMenuState *s, ClientSim *cs) {
    s->zoomFactor      = (int)zoomFactor;
    s->smoothScrolling = smoothScrollingEnabled;
    s->autoScrolling   = autoScrollingEnabled;
    s->showGunsight    = showGunsight;
    s->showPillLabels  = showPillLabels;
    s->showBaseLabels  = showBaseLabels;
    s->noOwnLabel      = !labelSelf;
    s->labelMsg        = (int)labelMsg;
    s->labelTank       = (int)labelTank;

    s->allowNewPlayers       = allowNewPlayers;
    s->soundEffects          = soundEffects;
    s->backgroundSound       = backgroundSound;
    s->useSoundKeepalive     = useSoundKeepalive;
    s->soundVolume           = soundVolume;
    s->newswireMessages      = showNewswireMessages;
    s->assistantMessages     = showAssistantMessages;
    s->aiMessages            = showAIMessages;
    s->networkStatusMessages = showNetworkStatusMessages;
    s->networkDebugMessages  = showNetworkDebugMessages;
    /* The same control and label the in-window WinBolo menu's Pause Game
       item is drawn from. */
    {
        const ClientPauseControl pc = pauseControlNow(cs);
        s->pauseGameShown   = pc.state != CLIENT_PAUSE_CONTROL_HIDDEN;
        s->pauseGameEnabled = pc.state == CLIENT_PAUSE_CONTROL_ENABLED;
        pauseControlLabel(pc, s->pauseGameTitle, sizeof(s->pauseGameTitle));
    }

    s->sysInfoOpen     = sdl3ImguiIsSysInfoOpen();
    s->netInfoOpen     = sdl3ImguiIsNetInfoOpen();
    s->gameInfoOpen    = sdl3ImguiIsGameInfoOpen();
    s->sendMsgOpen     = sdl3ImguiIsSendMsgOpen();
    /* Both of the panel's forms count, for the reason the in-window item's
     * comment gives: a desktop build in controller mode shows the in-window
     * panel, so reading the pop-out alone would leave the native item
     * unticked with the panel plainly on screen. */
    s->playersPanelShown = playersPanelShown();
    s->mapOverviewOpen    = sdl3ImguiIsMapOverviewOpen();
    s->mapOverviewEnabled = (cs != nullptr && clientSimIsRunning(cs) &&
                             !gameFrontFullScreen && !overviewSuppressed());
    s->overviewInWindow        = sdl3ImguiIsOverviewInWindowOpen();
    s->overviewInWindowEnabled = (cs != nullptr && clientSimIsRunning(cs) &&
                                  (!overviewSuppressed() || s_view3dApplied));
    s->fullScreenOn            = gameFrontFullScreen;

    int dispW = 99999, dispH = 99999;
    if (s_window) {
        SDL_DisplayID dispID = SDL_GetDisplayForWindow(s_window);
        SDL_Rect usable;
        if (SDL_GetDisplayUsableBounds(dispID, &usable)) {
            dispW = usable.w;
            dispH = usable.h;
        }
    }
    s->fit1x = (1 * SDL3_SCREEN_W <= dispW) && (1 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);
    s->fit2x = (2 * SDL3_SCREEN_W <= dispW) && (2 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);
    s->fit3x = (3 * SDL3_SCREEN_W <= dispW) && (3 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);
    s->fit4x = (4 * SDL3_SCREEN_W <= dispW) && (4 * SDL3_SCREEN_H + MENU_BAR_HEIGHT <= dispH);

    /* Alliance items — the same answer the in-window bars act on, so the two
     * surfaces cannot disagree about whether a click will do anything. The
     * native refresh copies these straight onto the items. allianceActionState
     * dereferences cs, so a NULL one skips the call and leaves both false,
     * which renders Request and Leave disabled during bring-up. */
    AllianceActionState mac = {};
    if (cs) mac = allianceActionState(cs);
    s->canRequest = mac.canRequest;
    s->canLeave   = mac.canLeave;

    /* Vote gating — same pre-compute as the in-window Players menu vote
     * block (count active human teams, check our own team assignment).
     * NULL cs leaves both predicates false, matching the alliance block. */
    bool voteRunning = false, voteCanSurrender = false;
    if (cs) {
        /* Votes return to the lobby; on a lobby-less server the server
         * rejects them, so disable the native Vote: items there too. */
        voteRunning = (clientSimGetNetStatus(cs) == netRunning) &&
                      clientSimIsLobbyAvailable(cs);
        if (voteRunning) {
            int activeTeams = 0;
            bool teamSeen[17] = {0};
            for (int i = 0; i < MAX_PLAYERS; i++) {
                const ClientLobbySlot *ls = clientSimGetLobbySlot(cs, (BYTE)i);
                if (!ls || !ls->connected || ls->isBot) continue;
                uint8_t t = ls->teamNumber;
                if (t == 0 || t > 16) continue;
                if (!teamSeen[t]) { teamSeen[t] = true; activeTeams++; }
            }
            const ClientLobbySlot *meSlot =
                clientSimGetLobbySlot(cs, clientSimGetMyPlayerNum(cs));
            bool meUnassigned = (meSlot && meSlot->teamNumber == 0);
            voteCanSurrender = (activeTeams == 2) && !meUnassigned;
        }
    }
    s->voteRunning      = voteRunning;
    s->voteCanSurrender = voteCanSurrender;

    /* Per-slot snapshot — uses the fresh ping accessor (the s_playerPing
     * cache is updated only when the server pushes; the accessor includes
     * unflushed local timing). Stale slot rows in the native menu are
     * cheap (one drawRect per refresh), so we fill all 16 unconditionally
     * and let mac_menubar_refresh() decide between view + numeric title. */
    /* The copy below takes sizeof p->name bytes out of s_playerName[i].
     * mac_menubar.h spells the field length as a literal to stay free of
     * global.h, so a divergence would read past the source array. */
    static_assert(sizeof(((struct MacPlayerSlot *)0)->name) == PLAYER_NAME_LEN,
                  "MacPlayerSlot.name must match PLAYER_NAME_LEN");
    for (int i = 0; i < MAX_PLAYERS; i++) {
        struct MacPlayerSlot *p = &s->players[i];
        p->enabled = s_playerEnabled[i];
        p->checked = s_playerChecked[i];
        if (p->enabled) {
            memcpy(p->name, s_playerName[i], sizeof p->name);
            p->name[sizeof p->name - 1] = '\0';
            memcpy(p->country, s_playerCountry[i], sizeof p->country);
            p->country[sizeof p->country - 1] = '\0';
            p->pflags = (int)s_playerFlags[i];
            p->ptype  = (int)s_playerClientType[i];
            p->ping   = cs ? (int)clientSimGetPlayerPing(cs, (BYTE)i) : 0;
            /* Band travels with the number so the native row doesn't
             * re-derive thresholds and lose the hysteresis. */
            p->pingBand = cs ? (int)clientSimGetPlayerPingBand(cs, (BYTE)i)
                             : PING_BAND_NONE;
        } else {
            p->name[0]    = '\0';
            p->country[0] = '\0';
            p->pflags     = 0;
            p->ptype      = 0;
            p->ping       = 0;
            p->pingBand   = PING_BAND_NONE;
        }
    }

    /* Brains submenu snapshot — parent is enabled-gated on aiActive (so
     * the menu is visible-but-disabled until an AI tank is in play); the
     * brain list is capped at 16 entries (mac_menubar refresh sizes its
     * NSMenuItem cache to match). The Settings entry is only meaningful
     * for Lua brains — ONNX brains have no set_setting hook. */
    s->aiActive           = cs ? (clientSimGetAiType(cs) != aiNone) : false;
    s->brainRunning       = luaBrainIsRunning();
    s->brainRunIdx        = luaBrainGetRunningIndex();
    s->brainSettingsShown = s->brainRunning && !mlBrainSingletonIsRunning();

    int totalBrains = luaBrainGetNum();
    int snapCount   = (totalBrains > 16) ? 16 : totalBrains;
    s->brainCount   = snapCount;
    for (int i = 0; i < snapCount; i++) {
        const char *name = luaBrainGetName(i);
        const char *src  = name ? name : "?";
        strncpy(s->brainNames[i], src, sizeof s->brainNames[i] - 1);
        s->brainNames[i][sizeof s->brainNames[i] - 1] = '\0';
    }

    /* Brains > Info Overlay: one row per script with a scenario panel this
       round, the rows renderScnPanelMenuItems draws in the in-window bar.
       Synced here as the in-window bar syncs before it draws, so the native
       bar sees the round as it is on the frame a panel arrives. */
    static_assert(SCN_PANEL_OWNERS + 1 <= MAC_MENU_SCN_PANELS,
                  "MacMenuState holds a row for every scenario panel owner "
                  "and one for the Scenario Text window");
    scnPanelViewsSync(cs);
    s->scnPanelCount = 0;
    if (scnPanelCanReopen()) {
        for (int i = 0; i < SCN_PANEL_OWNERS; i++) {
            const ScnPanelView &v = s_scnViews[i];
            if (!v.keyed) continue;
            const int n = s->scnPanelCount++;
            s->scnPanelOwner[n] = i;
            s->scnPanelShown[n] = v.shown;
            strncpy(s->scnPanelNames[n], v.name, sizeof s->scnPanelNames[n] - 1);
            s->scnPanelNames[n][sizeof s->scnPanelNames[n] - 1] = '\0';
        }
        if (s_scnText.menuListed) {
            const int n = s->scnPanelCount++;
            s->scnPanelOwner[n] = SCN_TEXT_OWNER;
            s->scnPanelShown[n] = gameFrontScnTextShown;
            strncpy(s->scnPanelNames[n], langGetText(STR_SCNTEXT_TITLE),
                    sizeof s->scnPanelNames[n] - 1);
            s->scnPanelNames[n][sizeof s->scnPanelNames[n] - 1] = '\0';
        }
    }
}
#endif

/* Drain any pending NAME_* reject (CTRL_COMMAND_REJECTED with a
 * CMD_REJECT_NAME_* reason) into the in-game message overlay when
 * we're not in the lobby. The lobby toast in lobbyRenderRejectToast
 * handles the in-lobby case; this closes the gap for in-game name
 * changes (WinBolo > Change Name, Settings > Player Name), which
 * non-WBN servers accept at any phase. Clearing the reject after
 * surfacing avoids re-showing the same line in the lobby toast on
 * return to lobby. Non-name reason codes (1-8) fall through and stay
 * pending so the lobby toast still surfaces them later.
 *
 * A refused player pause (CMD_PLAYER_PAUSE) is cleared here with no
 * message. The Pause Game control already greys itself for every refusal
 * the client can foresee, so a refusal only follows a second press sent
 * before the server's answer to the first arrived, or a state change on
 * its way; and left pending it would come up in the lobby toast after the
 * game as a refusal nobody can place. */
static void drainInGameNameReject(ClientSim *cs) {
    if (!cs) return;
    if (clientSimIsInLobby(cs)) return;
    if (clientSimGetLobbyLastRejectPacket(cs) == 0) return;
    if (clientSimGetLobbyLastRejectPacket(cs) == (uint8_t)CMD_PLAYER_PAUSE) {
        clientSimClearLobbyLastReject(cs);
        return;
    }
    langid msgId;
    switch (clientSimGetLobbyLastRejectReason(cs)) {
        case  9: msgId = STR_NAME_INVALID_EMPTY;           break;  /* CMD_REJECT_NAME_EMPTY */
        case 10: msgId = STR_NAME_INVALID_RESERVED_PREFIX; break;  /* CMD_REJECT_NAME_RESERVED_PREFIX */
        case 11: msgId = STR_NAME_INVALID_RESERVED_SUFFIX; break;  /* CMD_REJECT_NAME_RESERVED_SUFFIX */
        case 12: msgId = STR_NAME_INVALID_MIXED_SCRIPTS;   break;  /* CMD_REJECT_NAME_MIXED_SCRIPTS */
        case 13: msgId = STR_NAME_INVALID_CHARS;           break;  /* CMD_REJECT_NAME_INVALID */
        case 14: msgId = STR_DLGSETNAME_INUSE_ERR;         break;  /* CMD_REJECT_NAME_TAKEN */
        default: return;
    }
    clientSimNetStatusMessage(cs, langGetText(msgId));
    clientSimClearLobbyLastReject(cs);
}

/* Tutorial message overlay — same in-loop pattern as the pause menu, so the
   input gate suspends play and the solo-pause path freezes the sim while a
   message is up. Edge-detect open/close to toggle the freeze exactly once
   each way. Called from both the desktop and the tablet branch of the frame,
   so the one edge state serves both. */
static void renderTutorialOverlay(ClientSim *cs) {
    /* A scenario's popup (game.popup) waits in the client sim's queue
       until the overlay is free, then takes the overlay like a tutorial
       message does, so one popup shows at a time. It pauses the game only
       in a shipped tutorial (clientFrontPopupPausesGame). Which scripts may
       send one at all is the server's to say: while
       TUTORIAL_MAPS_SCRIPT_POPUPS is 0, only a shipped tutorial's script
       has game.popup (tutorialMapsScriptHasPopup). None is taken once the
       round is over: the close at the top of sdl3ImguiPumpAndRender would
       only shut it again. A popup that pauses the game waits for the
       player's first look at the map (tutorialMapsPopupMayOpen), so the map
       is behind it and not an empty picture. */
    if (cs != NULL && !tutorialOverlayIsOpen() &&
        !clientSimIsRoundOver(cs)) {
        static char s_popupText[SCN_POPUP_TEXT_MAX + 1];
        /* Under the client mutex: in a single-player game the server's
           thread puts popups on this queue as it publishes them. */
        clientMutexWaitFor();
        const OverviewMap *seen = clientSimGetOverviewMap(cs);
        const bool filled = seen != NULL && seen->generation != 0;
        bool mayOpen = true;
        if (filled) {
            s_popupMapUnseenSince = 0;
        } else {
            const Uint64 now = SDL_GetTicks();
            if (s_popupMapUnseenSince == 0) s_popupMapUnseenSince = now;
            mayOpen = tutorialMapsPopupMayOpen(
                clientFrontPopupPausesGame(cs), false,
                (unsigned long)(now - s_popupMapUnseenSince));
        }
        const bool took = mayOpen && clientSimTakeScnPopup(
                                         cs, s_popupText, sizeof(s_popupText));
        clientMutexRelease();
        if (took) tutorialOverlayShowText(s_popupText);
    }
    tutorialOverlayRender(cs);
    /* s_lastTutorialPause is the file static above: the round-end close
       in sdl3ImguiPumpAndRender lifts the pause through the same flag. */
    bool nowTutorialPause = tutorialOverlayIsOpen();
    if (nowTutorialPause != s_lastTutorialPause) {
        windowTutorialPause(cs, nowTutorialPause);
        s_lastTutorialPause = nowTutorialPause;
    }
}

/* Turn SDL text input off on the window with keyboard focus when that
   window's own ImGui context has no text field in use.

   Every ImGui context we run -- the game's, each pop-out's, the lobby's and
   the modal dialogs' -- has its own SDL3 backend, and the backend starts text
   input on whichever window holds keyboard focus, not on the window its
   context draws in. It stops it again only when that same context's field
   lets go, and a context destroyed with a field still active (the lobby, when
   the round starts with the caret in its chat line) never does. The game
   window is then left in text input for the whole round. That costs nothing
   on a plain layout, but under an input method it hands every key to the IME
   first: under a Taiwanese Bopomofo IME each Shift tap flips Chinese/English
   mode, Chinese mode swallows the letter keys, and Right Shift arrives with
   the extended flag set (scan code 0xE036), which SDL maps to no key at all,
   so a player who fires with Right Shift cannot fire.

   Run at the top of the frame, before any context starts its next one, and
   read each context's WantTextInputNextFrame: EndFrame sets it from the same
   IME data it hands the backend, so it states the field the backend last
   acted on. io.WantTextInput would not do -- it is only refreshed by NewFrame,
   and read for a pop-out between the game's NewFrame and the pop-out's it is a
   frame old, which cuts off a field the pop-out has just focused. Only the
   focused window is checked: keys go nowhere else, and a window that takes
   focus later is put right on that frame. Desktop only -- on the touch
   layouts text input is the on-screen keyboard, which their own code opens
   and closes. */
static void dropStrayTextInput(void) {
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    SDL_Window *focus = SDL_GetKeyboardFocus();
    if (focus == nullptr || !SDL_TextInputActive(focus)) return;

    ImGuiContext *owner = nullptr;
    if (focus == s_window) {
        owner = s_mainImguiCtx;
    } else {
        for (int i = 0; i < POPOUT_COUNT; i++) {
            if (s_popOuts[i]->open && s_popOuts[i]->window == focus) {
                owner = s_popOuts[i]->imguiCtx;
                break;
            }
        }
    }
    /* Not a window this frame draws: leave it to whoever owns it. */
    if (owner == nullptr) return;

    /* 1 while a field holds the caret; 0, or -1 before the context's first
       frame ends, when none does. */
    if (owner->WantTextInputNextFrame != 1) {
        SDL_StopTextInput(focus);
    }
#endif
}

/* The work of sdl3ImguiPumpAndRender that is not drawing. It is a function of
 * its own because the desktop game loop calls it alone on a pass that draws
 * no frame (the game window is minimised). Nothing here may start an ImGui
 * frame, queue ImGui input or touch a renderer: on such a pass no frame
 * follows to use any of it. */
void sdl3ImguiPumpNoDraw(ClientSim *cs) {
    /* The preferences' trailing write and the window-settings dirty flag,
     * once a pass in a game. Here and not in sdl3ImguiProcessEvents because
     * every driver's game loop calls this, and the touch layouts (iOS,
     * Android) handle their own events: from there a setting changed in a
     * game reached the disk only when the game ended. The throttle in
     * gameFrontSaveWindowSettings drops moves/resizes that arrive inside its
     * 500ms window, so pumping each pass also flushes the trailing event in
     * a drag burst once idle. */
    gameFrontPumpDirty();

    if (!s_window || !s_renderer) return;

    /* One read a frame, ahead of the menu bars and the suppression points
       below. A frame of staleness costs nothing: the setting is lobby-only
       and cannot change while a game runs. */
    s_noOverview = (cs != nullptr && !clientSimIsSpectator(cs) &&
                    (clientSimGetClassicMode(cs) ||
                     clientSimGetOverviewWindow(cs) ==
                         (uint8_t)overviewWindowNone));

    /* Mirror who we are allied with, for code that draws a player and has no
     * sim to ask — the tank labels on the map, which pick a bot's chip by it.
     * One read a frame, like the line above: an alliance forms or breaks on a
     * packet, and a frame of staleness on a map label is not worth a callback.
     * Cleared when there is no sim so a label cannot carry last game's sides
     * into the next one. */
    {
        /* A spectator is allied with nobody: they hold a slot number that is
         * not a playing tank, and asking the alliance of a slot that is not
         * in use is a question with no answer worth trusting. Guarded the
         * same way s_classicMode is two lines above. */
        const bool allyKnown = (cs != nullptr && !clientSimIsSpectator(cs));
        const BYTE allySelf  = allyKnown ? clientSimGetMyPlayerNum(cs) : 0;
        for (int i = 0; i < MAX_PLAYERS; i++) {
            s_playerIsAlly[i] = (allyKnown && i != (int)allySelf &&
                                 clientSimIsPlayerAlly(cs, allySelf, (BYTE)i));
        }
    }

#if defined(WINBOLO_VOICE)
    /* Which slot is ours, for the drawers that have no ClientSim of their own
       — the tank labels. Back to not-known without one, so nothing outside a
       game reads the last game's slot as still ours. */
    s_selfPlayerNum = (cs != nullptr)
                          ? (unsigned char)clientSimGetMyPlayerNum(cs)
                          : (unsigned char)PLAYER_SELF_UNKNOWN;
#endif

    /* Sync Steam Input action set to current gameplay context.  Must
       run before any consumer of action data (edge triggers below
       and the input wiring downstream). */
    update_steam_input_action_set(cs);

#ifdef __APPLE__
    if (!uiModeIsTablet()) {
        MacMenuState mms = {};
        populateMacMenuState(&mms, cs);
        mac_menubar_refresh(&mms);
    }
#endif
}

void sdl3ImguiPumpAndRender(ClientSim *cs) {
    /* The part that is not drawing: the preferences' write, the per-frame
       mirrors, the Steam Input action set and the macOS menu bar. */
    sdl3ImguiPumpNoDraw(cs);

    if (!s_window || !s_renderer) return;

    /* Feed ImGui gamepad nav from Steam Input on Path A — must run
       before NewFrame so the events are visible to ImGui this frame. It
       queues ImGui input, so it belongs to the part that draws: on a pass
       with no frame the events would queue with no frame to take them. */
    imguiSteamNavFeedCurrentContext();

    /* Apply a pending UI-scale change here — after the previous frame's
       SDL_RenderPresent and before this frame's NewFrame — so rebuilding the
       font atlas can't race draw data still queued against the old texture. */
    if (s_pendingUiScaleRebuild) {
        s_pendingUiScaleRebuild = false;
        applyMainContextUiScale();
    }

    /* Same window for a skin change — the previous frame's draw data, which
       can reference the old tile texture, has already been presented. */
    if (s_pendingSkinReload) {
        s_pendingSkinReload = false;
        gameFrontReloadSkins();
    }

#ifdef __EMSCRIPTEN__
    /* The overview window's map, while nothing of this frame's ImGui draw
       list exists yet and after a skin reload has rebuilt the tile sheet. The
       game view and the full screen map were drawn before this call, so the
       target switch lands between whole draws, as theirs does. */
    mapOverviewPanelRenderOffscreen(cs);
#endif
#if defined(WINBOLO_SCENE3D)
    /* The 3D view's corner map, for the same reason and at the same point:
       the 3D scene was drawn before this call, from the snapshot the map is
       drawn from. */
    view3dInsetRenderOffscreen();
#endif

    /* Ahead of every context's NewFrame this frame; see its comment. */
    dropStrayTextInput();

    /* Build the ImGui frame */
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    dialogResetTextInputArea(s_window);

    /* Override ImGui's DisplaySize for tablet and Deck modes.
       In both, SDL logical presentation scales the whole window, so ImGui
       needs to render in that coordinate space — otherwise dialogs draw
       at native pixel coords inside a logical surface and scale wrong.
       In desktop mode, ImGui renders at native window coordinates (no override)
       because the game is blitted to a scaled rect, not the whole window. */
    if (uiModeIsTablet() || uiModeIsSteamDeck()) {
        int logW = 0, logH = 0;
        SDL_RendererLogicalPresentation logMode;
        SDL_GetRenderLogicalPresentation(s_renderer, &logW, &logH, &logMode);
        if (logW > 0 && logH > 0 && logMode != SDL_LOGICAL_PRESENTATION_DISABLED) {
            ImGuiIO &io = ImGui::GetIO();
            io.DisplaySize = ImVec2((float)logW, (float)logH);
            io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
        }
    }

    ImGui::NewFrame();
    s_closeAllPopups = false;
    s_sendMsgPanelFocused = false;   /* set again if the panel is drawn */

    /* Clear nav focus when user clicked in the game area last frame,
       so menu close does not restore focus to an ImGui window. */
    if (s_clearNavFocus) {
        ImGui::SetWindowFocus(nullptr);
        s_clearNavFocus = false;
    }

    /* Keep the keyboard with the game during active play. With
       NavEnableKeyboard on, clicking the menu bar (or just closing a menu)
       leaves an ImGui window nav-focused, which latches io.WantCaptureKeyboard
       true indefinitely — the swallow in sdl3ImguiProcessEvents then eats
       event-driven game keys like Tank View, trapping the player in pill view.
       So while a game is running and no panel, popup, menu, or text field is
       genuinely using ImGui, drop any lingering nav focus each frame.

       Hold off only while an ImGui item is actively held (ActiveId != 0):
       dropping focus there clears the active item mid-press, so an in-game
       overlay button (vote Yes/No, alliance Accept/Decline) gets pressed but
       never fires — the release lands with no active id to complete the
       click. An active item also means the player is driving the UI, not the
       tank, so the keyboard isn't being stolen from the game in that instant;
       the drop resumes the moment the press completes and ActiveId clears.

       A panel that shares the keyboard counts as no panel here: it is still
       mouse-driven, since the drop waits for ActiveId, but left focused it
       would keep the same latch and eat those same keys. Send Message is not
       among them, because this would pull the focus its text box is asking
       for on the frames before WantTextInput comes up. */
    bool onlySharingPanels = panelsShareKeyboard() &&
        !s_showSendMsg && !s_showSettings && !s_brainSettingsOpen &&
        !s_allianceVisible && GImGui->OpenPopupStack.Size == 0;
    if (cs && !clientSimIsInLobby(cs) &&
        (!sdl3ImguiIsDialogOpen() || onlySharingPanels) &&
        !ImGui::GetIO().WantTextInput &&
        GImGui->ActiveId == 0) {
        ImGui::SetWindowFocus(nullptr);
    }

    /* Fold this frame's controller activity into the last-used device so the
       menu bar (below) and controller-mode UI track it.  Keyboard/mouse use
       arrives as SDL events (inputSourceUpdate in the event pump); Steam
       Input controller input does not, so poll it here. */
    inputSourceTick();

    /* The round has ended (the game-over hold, the lobby or the countdown):
       close a tutorial message or scenario popup still showing. The
       round-end screen and the lobby take the window over and never draw
       it, so left open it would sit frozen under them where the player can
       neither read nor dismiss it, and its solo pause would hold. Done
       ahead of the lobby seam below, which returns before the overlay's
       own render, and the pause is lifted here for the same reason. */
    if (cs && clientSimIsRoundOver(cs) && tutorialOverlayIsOpen()) {
        tutorialOverlayClose();
        tutorialOverlayRender(cs);   /* takes the popup off ImGui's stack */
        if (s_lastTutorialPause) {
            windowTutorialPause(cs, false);
            s_lastTutorialPause = false;
        }
    }

    /* In-game lobby (non-blocking host, e.g. the WASM client).
     *
     * On desktop and iOS the lobby is a separate BLOCKING modal
     * (imguiLobbyShow) with its own ImGui context, and this per-frame pump
     * never runs while it is up; their game loops leave before drawing a
     * frame once clientFrontInLobbyPhase is true — so clientSimIsInLobby(cs)
     * is ALWAYS false here for them and every branch below is a no-op. On the WASM client this is
     * the only loop, so build the lobby into the shared frame and skip the
     * in-game HUD / menu bar / panels, then close out the frame the same way
     * the normal tail does.
     *
     * Release the per-frame lobby state on the edge out of the lobby (game
     * start, or a confirmed Leave) so its map-preview texture / popup
     * buffers don't leak and a later return to lobby starts clean. */
    {
        static bool s_wasInLobby = false;
        bool nowInLobby = (cs && clientSimIsInLobby(cs));
        if (s_wasInLobby && !nowInLobby) {
            imguiLobbyFrameReset();
            /* The desktop loop does this as it opens the game view; here the
               ClientSim outlives the round the same way. */
            if (cs) sdl3ImguiNewGame(cs);
            /* Lobby → running edge: play the game-start jingle, mirroring
               the desktop blocking loop's netRunning break. A Leave or a
               dropped connection exits the lobby too, but not into
               netRunning, so those stay silent. (Desktop never takes this
               edge — the blocking lobby owns the frame while inLobby.) */
            if (cs && clientSimGetNetStatus(cs) == netRunning) {
                soundPlayEffect(lobbyGameStart);
            }
        }
        s_wasInLobby = nowInLobby;

        if (nowInLobby) {
            /* The lobby frame returns below, ahead of the panel pass and the
               pop-out pump, so the scenario panels' OS windows are put away
               here: a panel belongs to the round it was sent in. */
            scnPanelViewsRetireAll();
#if defined(WINBOLO_VOICE)
            /* The lobby's push-to-talk poll, which the blocking modal runs in
               its own loop. This host ticks voice earlier in the frame, so the
               answer reaches the runtime on the next one; what matters is that
               it is written every frame, so a key held as the game ended does
               not leave the microphone open across the lobby. */
            imguiLobbyPushToTalkPoll();
#endif
            if (imguiLobbyRenderFrame(cs) == LOBBY_FRAME_LEFT) {
                /* Confirmed Leave: drop the connection, then go wherever
                   this host goes when a game ends. The disconnect alone
                   strands the player in a frozen lobby: it tears down the
                   transport without touching netStat or inLobby, and
                   inLobby is only
                   cleared by the CTRL_GAME_PHASE_RUNNING control event,
                   which cannot arrive once the transport is gone. */
                clientSimDisconnect(cs);
#ifdef __EMSCRIPTEN__
                /* The browser runs no lobby loop that returns to the menu the
                   way winbolo.c's does after imguiLobbyShow returns 0, so ask
                   the page's game loop to end the game; it then shows the
                   menu. Ordered after the disconnect so
                   transportUdpClientDestroy still gets its graceful
                   PACKET_QUIT out over a live socket. */
                windowLeaveGame();
#elif BOLO_MOBILE
                /* The iOS driver's game loop ends on this and goes back to
                   the menu, as it does when a game ends. */
                windowNewGame();
#endif
            }
            /* The lobby's copy of the Key Setup popup. This host draws the
               lobby inside the shared frame and returns below, before the
               in-game popup draw further down, so a binding opened from the
               lobby would otherwise have nothing drawing it. NULL rather than
               cs: the popup seeds its checkboxes from a live tank when it is
               given one, and a lobby has no tank. */
            imguiKeySetupRenderInGamePopup(NULL);
            keyboardUpdate();
            dialogDrawNavOutline();
            ImGui::Render();
            ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), s_renderer);
            return;
        }
    }

    /* First window of the frame, so the full-window map reads as the backdrop
       every panel, overlay and dialog that follows sits on. Submitting it here
       is not what holds it there — see the reorder inside. */
#if defined(WINBOLO_SCENE3D)
    view3dFrame(cs);
#endif
    renderOverviewInWindow(cs);

    /* Pause-overlay open trigger: the controller's Menu/☰ button (the bound
       Pause action, default Start). Opens whenever a controller is connected
       — matches the Escape-key trigger — so pad users always have a way in,
       even on desktop where the Controller Mode pref is off. */
    if (inputGamepadIsPauseEdge() && inputGamepadIsConnected()) {
        deckPauseOpen();
    }
    /* Active-controller-disconnect: show the "Controller Disconnected" dialog
       so the player knows their pad dropped (battery dies, dongle drops) and
       can reconnect or carry on with keyboard/mouse.  The edge comes from the
       Steam Input device hot-plug callback (or SDL removal) — it only fires
       for a real controller, so no pref gate is needed.  In a solo game
       (single-player / tutorial) freeze the sim via the shared pause path;
       multiplayer keeps running.  Shown in-game and in the in-game lobby.
       Skipped on tablet (mobile has its own touch UX) because the dialog is
       only rendered in the non-tablet branch below; opening it here would
       freeze a solo game behind a modal that never draws. */
    if (inputGamepadConsumeActiveDisconnect() && !uiModeIsTablet() &&
        !controllerDisconnectIsOpen()) {
        controllerDisconnectOpen();
        windowControllerLostPause(cs, true);
    }
    /* Auto-dismiss when a REAL controller is (re)connected.  Must use real
       presence, not inputGamepadIsConnected() — the latter is pinned true by
       the Steam Input virtual controller, which would dismiss the dialog the
       instant it opened. A solo game paused for the lost pad is let go
       whether or not the box is up at that moment. */
    if ((controllerDisconnectIsOpen() ||
         clientFrontPauseIsOn(CLIENT_FRONT_PAUSE_CONTROLLER_LOST)) &&
        inputGamepadRealControllerConnected()) {
        controllerDisconnectClose();
        windowControllerLostPause(cs, false);
    }
    /* Quick-chat open trigger: D-pad UP, in-game only.  Gamepad-universal
       (not Deck-gated) — desktop gamepad players also benefit.  Skipped
       in lobby because the lobby has its own chat UI, and skipped while
       any in-game panel / overlay is open (settings, players, send-msg,
       pause, popups) so D-pad nav inside those windows isn't also
       interpreted as a quick-chat open. */
    if (inputGamepadIsQuickChatEdge() && cs && !clientSimIsInLobby(cs) &&
        !sdl3ImguiIsDialogOpen() && !quickChatIsOpen()) {
        quickChatOpen();
    }

    /* B button — close the topmost open in-game panel.  Modal popups
       (pause, quick-chat) close themselves via the p_open passed to
       BeginPopupModal; ImGui's NavCancel only closes non-modal popups.
       Regular ImGui windows (Settings, Players, Send Message, etc.)
       aren't auto-closed by anything, so handle them here.  Skipped
       while a popup is on the stack or a text input is active — those
       want B for popup-close / clear-text first.

       Accept both the SDL gamepad B (desktop pad) and Escape: on a
       Steam launch Steam Input grabs the physical pad and hides it from
       SDL, so B never arrives as ImGuiKey_GamepadFaceRight — it's
       injected as Escape by imguiSteamNavFeedCurrentContext (and the
       keyboard Escape lands the same way).  Without the Escape branch
       these panels can't be closed with B on the Deck. */
    {
        ImGuiContext *ctx = ImGui::GetCurrentContext();
        bool anyPopup = (ctx && ctx->OpenPopupStack.Size > 0);
        bool cancelEdge =
            (inputGamepadIsConnected() &&
             ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        bool cancelClosedPanel = false;
        if (cancelEdge && !anyPopup && !ImGui::GetIO().WantTextInput) {
            /* The info windows open on top of Settings, so B must close them
               before Settings — check them first in the ladder. */
            if      (s_showSysInfo)        { s_showSysInfo = false;      cancelClosedPanel = true; }
            else if (s_showNetInfo)        { s_showNetInfo = false;      cancelClosedPanel = true; }
            else if (s_showGameInfo)       { s_showGameInfo = false;     cancelClosedPanel = true; }
            else if (s_showSettings)       { s_showSettings = false;     cancelClosedPanel = true; }
            else if (s_showSendMsg)        { s_showSendMsg = false;      cancelClosedPanel = true; }
            else if (s_showPlayersPanel)   { s_showPlayersPanel = false; cancelClosedPanel = true; }
            else if (s_brainSettingsOpen)  { s_brainSettingsOpen = false;cancelClosedPanel = true; }
            else if (s_allianceVisible)    { s_allianceVisible = false;  cancelClosedPanel = true; }
        }

#if defined(__ANDROID__)
        /* The system Back key arrives as Escape (main_android.c's event
           filter). When it closed nothing above, it opens Settings, as the
           gear does; Settings open, the ladder above has just closed it, so
           Back closes what Back opened. This takes the place of the pause
           overlay a pad's Escape opens on the desktop: the pad's own Start
           button still opens that, and a keyboard's Escape on Android means
           the same as Back. */
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
            !anyPopup && !cancelClosedPanel && !ImGui::GetIO().WantTextInput &&
            cs && !clientSimIsInLobby(cs) &&
            !deckPauseIsOpen() && !sdl3ImguiIsDialogOpen()) {
            sdl3ImguiShowSettings();
        }
#else
        /* Escape opens the pause overlay when a controller is connected and
           nothing else is in the way — mirrors the Start-button trigger so
           keyboard + pad users both have a way in (the menu bar is hidden in
           controller mode). Only when Escape didn't just close a panel/popup
           and we're in an active game (not the lobby). */
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
            inputGamepadIsConnected() &&
            !anyPopup && !cancelClosedPanel && !ImGui::GetIO().WantTextInput &&
            cs && !clientSimIsInLobby(cs) &&
            !deckPauseIsOpen() && !sdl3ImguiIsDialogOpen()) {
            deckPauseOpen();
        }
#endif
    }

    /* Smart-ping menu and markers. Drawn before the tablet controls and the
       menu bar so a control the player is holding stays on top of a ping
       marker that happens to land under it, and in both UI modes because a
       received ping has to show wherever the game is being played. */
    if (cs && !clientSimIsInLobby(cs)) {
        /* Where a ping chord may land next poll. The overview records its own
           surface in renderOverviewInWindow, earlier in this frame; this is
           the classic view's turn. It has no item of its own to hover-test,
           so "not over a panel" is ImGui's own capture flag — which was
           settled from the previous frame's hit-test, which is exactly the
           frame the next event will be answered against. */
        if (!sdl3DrawIsOverviewInWindow()) {
            pingOverlaySetClassicSurface(!ImGui::GetIO().WantCaptureMouse);
        }
        pingOverlayDraw(cs);
    } else {
        pingOverlayClearSurface();
    }

    if (uiModeIsTablet()) {
        sdl3ImguiTabletOverlay(cs);
        /* The tutorial runs in the tablet layout too; its messages carry
           touch wording there (tutorial_text.c). On iOS, and on a desktop or
           web client that a small touch screen puts in this layout, where the
           tutorial used to stop on its first message because nothing drew it;
           drawing it there is intended. */
        renderTutorialOverlay(cs);
    } else {
    /* The in-window menu bar: everywhere but macOS, whose menus are native,
       and iOS and Android, where no app draws a menu bar of its own: the
       tablets' classic screen has the touch controls' buttons in its place
       (below). */
#if !defined(__APPLE__) && !defined(__ANDROID__)
        /* Show the menu bar only when the player's last-used device is the
           keyboard/mouse.  A connected-but-idle controller doesn't hide it,
           and reaching for the mouse/keyboard brings it back; using the
           controller hides it again (the pause overlay is the pad's way in).
           Kept hidden while the controller-disconnected dialog is up so the
           strip doesn't flash behind the modal.  macOS routes the menu
           through native NSMenu so the in-window bar is never drawn there.
           Never draw it in controller-first mode (the Steam Deck) — the
           Deck's virtual pad reports as keyboard input, which would
           otherwise let the bar show; this also matches sdl3draw.c
           reserving zero menu-bar height under uiShouldUseControllerMode(). */
        if (inputSourceCurrent() == INPUT_SOURCE_KEYBOARD &&
            !controllerDisconnectIsOpen() &&
            !uiShouldUseControllerMode()) {
            renderMenuBar(cs);
        }
#endif
        /* The touch controls on the classic screen, where the platform offers
           them (the iPad): laid out every frame of a game, drawn while the
           last input was a finger. */
        if (inputTouchClassicControlsOffered() && cs != nullptr &&
            clientSimIsRunning(cs)) {
            sdl3ImguiTabletOverlay(cs);
        }
        /* Pause overlay + quick-chat overlay (no-ops when closed). */
        deckPauseRender(cs);
        /* Freeze a solo game while the pause overlay is up — single-player /
           tutorial only; multiplayer keeps running or the player is booted for
           idling.  Edge-detect the overlay open/close so the shared solo-pause
           path toggles exactly once each way, mirroring the disconnect dialog.
           Checked after deckPauseRender so deckPauseIsOpen() reflects this
           frame's state (the open trigger sets a pending flag the render
           consumes). */
        {
            static bool s_lastDeckPause = false;
            bool nowDeckPause = deckPauseIsOpen();
            if (nowDeckPause != s_lastDeckPause) {
                windowDeckPause(cs, nowDeckPause);
                s_lastDeckPause = nowDeckPause;
            }
        }
        renderTutorialOverlay(cs);
        quickChatRender(cs);
        renderCtrlSendMsg(cs);

        /* Controller-disconnected dialog.  Returns true the frame the
           "keyboard and mouse" button is pressed — it has already switched
           controller mode off and closed itself, so just unpause any solo
           game (no-op in multiplayer). */
        if (controllerDisconnectRender()) {
            windowControllerLostPause(cs, false);
        }
    }

    /* Retract any open menu-bar dropdown when a panel/chat was just opened, so
       the two don't render active at once. Modals (pause, quick-chat, password,
       change-name, key-setup) are left open. */
    if (s_closeMenuPopups) {
        ImGui::ClosePopupsExceptModals();
        s_closeMenuPopups = false;
    }

    renderBrainSettingsWindow();
    renderSettingsPanel(cs);
#if defined(WINBOLO_SCENE3D)
    /* The Skin tab's skin turntable, let go of once the panel or its tab
       has been shut for a moment. */
    skinTurntable3dReleaseIfUnseen();
#endif
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    /* The "Keep this display mode?" box after a resolution is applied in
       Settings. Drawn here, not in the panel, so it stays up and counts down
       with the panel closed; a revert goes out through the same deferred
       full screen change as the panel's. */
    {
        SettingsRenderCtx keepCtx = {};
        keepCtx.cs = cs;
        keepCtx.inGame = true;
        keepCtx.pendingZoom = 255;
        keepCtx.pendingFullScreen = -1;
        imguiDisplayModeKeepBox(&keepCtx);
        if (keepCtx.pendingFullScreen >= 0) s_pendingFullScreen = keepCtx.pendingFullScreen;
    }
#endif

    /* Info panels — standard ImGui windows in the main context */
    renderSysInfoPanel();
    renderNetInfoPanel(cs);
    renderGameInfoPanel(cs);
#ifdef __EMSCRIPTEN__
    renderMapOverviewPanel(cs);
#endif
    renderSendMsgPanel(cs);
    renderPlayersPanel(cs);
    renderScenarioPanels(cs);
    renderScenarioText(cs, false);

    /* Modal dialogs */
    aboutPopupRender();
    renderChangeNameModal(cs);
    renderAllianceRequest(cs);
    renderGameVoteWidgets(cs);
    /* The player's own pause is turned off on the first frame in which they
       could no longer have turned it on: a pause left on when the game ends
       or the player leaves it must not freeze the next game. */
    if (userGamePaused() && !userPauseAllowed(cs)) {
        windowUserPause(cs, false);
    }
#if defined(WINBOLO_SCENE3D)
    /* The automatic 3D quality check: its first-time offer, where a game
       drawn by the 3D view can be paused by the player and nothing else has
       them (never in the tablet layout), and the question and the box
       saying what it came to for a check asked for in this game, from the
       offer or from the Settings panel, which is drawn above. */
    if (cs) {
        bool otherBoxUp = sdl3ImguiIsDialogOpen() || tutorialOverlayIsOpen() ||
                          deckPauseIsOpen() || quickChatIsOpen() ||
                          controllerDisconnectIsOpen() || userGamePaused();
        imguiAutoQualityGameFrame(cs,
                                  !uiModeIsTablet() && s_view3dApplied &&
                                      clientSimIsRunning(cs),
                                  userPauseAllowed(cs), otherBoxUp);
        /* WINBOLO_DEBUG_SETTINGS3D, for machines with nobody at them: the
           Settings panel opened on its 3D tab, once, five seconds into the
           game. */
        static Uint64 debugSince = 0;
        static int debugOpen = -1;  /* -1 not looked, 0 no or done, 1 waiting */
        if (debugOpen < 0) {
            debugOpen = debugSwitchGet("WINBOLO_DEBUG_SETTINGS3D") != nullptr ? 1 : 0;
        }
        if (debugOpen == 1 && clientSimIsRunning(cs)) {
            if (debugSince == 0) debugSince = SDL_GetTicks();
            if (SDL_GetTicks() - debugSince >= 5000) {
                debugOpen = 0;
                sdl3ImguiOpenSettings3dTab();
            }
        }
    }
#endif
#if defined(WINBOLO_FRAME_GRAPH)
    {
        /* The key as the WINBOLO_DEBUG_UI script presses it, which sends no
           key event: nothing without a script. */
        static bool was = false;
        keyItems keys;
        windowGetKeys(&keys);
        bool down = keys.kiFrameGraph > 0 &&
                    sdl3DrawDebugUiKeyHeld((SDL_Scancode)keys.kiFrameGraph);
        if (down && !was) frameGraphSetShown(!frameGraphShown());
        was = down;
    }
    imguiFrameGraphOverlay(s_window);
#endif
    /* The in-game Settings panel pauses the game while it is open, where the
       player could pause it themselves, and the pause ends on the first frame
       in which the panel is closed or pausing is no longer allowed. Checked
       here, after every place in this frame that opens or closes the panel;
       a change made later in the frame or between frames is picked up on the
       next one. Compared with the reason's own state rather than a copy, so
       the driver turning it off when it leaves the game cannot leave the two
       out of step. */
    {
        bool holdsGame = s_showSettings;
#if defined(WINBOLO_SCENE3D)
        /* The automatic 3D quality check's question, its runs and the box
           saying what it came to hold the game the same way. While the runs
           have the window this is not looked at again, so the pause stays
           on until the first game frame after the box is closed. */
        holdsGame = holdsGame || imguiAutoQualityHoldsGame();
#endif
        bool wantSettingsPause = holdsGame && userPauseAllowed(cs);
        if (wantSettingsPause != clientFrontPauseIsOn(CLIENT_FRONT_PAUSE_SETTINGS)) {
            windowSettingsPause(cs, wantSettingsPause);
        }
    }
    /* The Paused note, after the two checks above so it shows the player's
       pause as it stands from here on: there in the frame the pause turns
       on, and gone in the frame it ends. */
    renderPauseNote(cs);
    /* Per-frame tick that emits the 3/2/1 newswire lines while a
     * vote-driven back-to-lobby is in-flight. Counts off the local
     * clock; no per-second server broadcast involved. */
    clientSimTickLobbyReturnCountdown(cs);
    /* Surface in-game CMD_REJECT_NAME_* rejects through the message
     * overlay. The lobby toast handles the in-lobby case. */
    drainInGameNameReject(cs);
    imguiKeySetupRenderInGamePopup(cs);
    renderJoinConfirmModal();

    /* Extra render callback (e.g. Android players panel) */
    if (s_extraRenderFn) {
        s_extraRenderFn(cs);
    }

    /* Tablet: close all panels/popups when user taps outside dialog windows */
    if (uiModeIsTablet() && ImGui::IsMouseClicked(0)) {
        ImGuiContext *g = ImGui::GetCurrentContext();
        bool anyDialogOpen = s_showSysInfo || s_showNetInfo || s_showGameInfo ||
                             s_showSendMsg || s_showPlayersPanel || s_showSettings ||
                             s_brainSettingsOpen || s_allianceVisible ||
                             g->OpenPopupStack.Size > 0;

        if (anyDialogOpen) {
            /* Check if tap landed inside any dialog/popup window (not the
               full-screen background or tablet overlay windows). */
            static const char *dialogNames[] = {
                "###sysinfo", "###netinfo", "###gameinfo",
                "###sendmsg", "###playerspanel", "###settings",
                "###brainsettings", "###alliancereq",
                "###about", "###thirdparty", "###authors", "###changename",
                "###passwordreq", "###keysetup",
            };
            bool overDialog = false;
            for (int i = 0; i < (int)(sizeof(dialogNames) / sizeof(dialogNames[0])); i++) {
                ImGuiWindow *w = ImGui::FindWindowByName(dialogNames[i]);
                if (w && w->Active && w->WasActive) {
                    if (ImGui::IsMouseHoveringRect(w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y), false)) {
                        overDialog = true;
                        break;
                    }
                }
            }
            /* Also check popup stack windows (modals) */
            if (!overDialog) {
                for (int i = 0; i < g->OpenPopupStack.Size; i++) {
                    ImGuiWindow *w = g->OpenPopupStack[i].Window;
                    if (w && w->Active) {
                        if (ImGui::IsMouseHoveringRect(w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y), false)) {
                            overDialog = true;
                            break;
                        }
                    }
                }
            }
            if (!overDialog) {
                s_showSysInfo        = false;
                s_showNetInfo        = false;
                s_showGameInfo       = false;
                s_showSendMsg        = false;
                s_showPlayersPanel   = false;
                s_showSettings       = false;
                s_brainSettingsOpen  = false;
                s_allianceVisible    = false;
                s_closeAllPopups = true;
                aboutPopupCloseAll();
                dialogDismissKeyboard(s_window);
            }
        }
    }


    /* The 3D view's loading screen, over everything of the frame. */
#if defined(WINBOLO_SCENE3D)
    view3dPrepareScreen();
#endif

    /* Controller text entry: bring up Steam's floating keyboard or ours (or
       neither) for this frame and draw / inject ours if it is up. */
    keyboardUpdate();

    dialogDrawNavOutline();
    ImGui::EndFrame();
    dialogDrawNavOutline();
    ImGui::Render();
#if defined(WINBOLO_SCENE3D)
    photoKeepOwnDrawing(ImGui::GetDrawData());
#endif
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), s_renderer);

    /* Render pop-out windows */
    {
        ImGuiContext *mainCtx = ImGui::GetCurrentContext();

        if (popOutBeginFrame(&s_popSysInfo)) {
            popOutBeginContent();
            renderSysInfoContent();
            popOutEndContent(&s_popSysInfo);
            popOutEndFrame(&s_popSysInfo);
        }
        if (popOutBeginFrame(&s_popNetInfo)) {
            popOutBeginContent();
            renderNetInfoContent(cs);
            popOutEndContent(&s_popNetInfo);
            popOutEndFrame(&s_popNetInfo);
        }
        if (popOutBeginFrame(&s_popGameInfo)) {
            popOutBeginContent();
            renderGameInfoContent(cs);
            popOutEndContent(&s_popGameInfo);
            popOutEndFrame(&s_popGameInfo);
        }
        if (popOutBeginFrame(&s_popSendMsg)) {
            popOutBeginContent();
            renderSendMsgContent(cs);
            popOutEndContent(&s_popSendMsg);
            popOutEndFrame(&s_popSendMsg);
        }
        if (popOutBeginFrame(&s_popPlayers)) {
            popOutBeginContent();
            renderPlayersContent(cs);
            popOutEndContent(&s_popPlayers);
            popOutEndFrame(&s_popPlayers);
        }
        /* The overview shows what this game has revealed, so it goes away
           with the game rather than sitting over the lobby. Hidden, not
           destroyed — see popOutHide. That hide leaves
           gameFrontShowMapOverview alone, so a player who had the overview up
           gets it back when the next game starts; only an explicit close
           forgets it. Going through sdl3ImguiShowMapOverview rather than
           mapOverviewOpen keeps the reopen behind the same platform and
           tablet tests every other caller uses. */
        bool overviewRunning = (cs != nullptr && clientSimIsRunning(cs));
        if (!overviewRunning) {
            mapOverviewHide();
            /* The in-window map view goes with the game for the same reason.
               What the window does from there is overviewInWindowSet's call:
               windowed for the lobby when app full screen is off, still full
               screen when it is on. */
#if defined(WINBOLO_SCENE3D)
            view3dGameOver();
#endif
            overviewInWindowSet(false);
        } else if (!s_overviewWasRunning) {
            /* Only one of the two can come back, because full screen mode
               draws the map itself: the in-window view when the app is full
               screen, the pop-out on its own flag when it is not. */
            /* On the web the full screen map is only ever the player's request, so a game starts in the normal view whatever the browser's full screen state. */
            if (gameFrontFullScreen &&
                (fullScreenFlagIsMapChoice(s_window) || tabletFullScreenOffered()))
                sdl3ImguiShowOverviewInWindow(true);
            else if (gameFrontShowMapOverview) sdl3ImguiShowMapOverview(true);
        }
        s_overviewWasRunning = overviewRunning;
        /* Draw the map into the view's offscreen before the pop-out's ImGui
           frame opens: it swaps the render target and re-points the tile
           sampler, neither of which belongs in the middle of the draw list
           ImGui is about to build. */
        if (s_popMapOverview.open && s_popMapOverview.window) {
            if (!s_overviewView) {
                s_overviewView = overviewViewCreate();
                /* The view is made once per process, so this is the one
                   moment the saved camera state is applied — after it, the
                   camera is whatever the player has since done to it. */
                OverviewCamera *cam = overviewViewCamera(s_overviewView);
                if (cam) {
                    overviewCameraSetZoomScale(cam, gameFrontOverviewZoom);
                    cam->follow = gameFrontOverviewFollow;
                }
            }
            if (!s_overviewSnapshot) {
                s_overviewSnapshot = overviewSnapshotCreate();
            }
            SDL_Texture *ovTiles = overviewEnsureTiles(s_popMapOverview.renderer);
            SDL_Texture *ovCross =
                overviewEnsureCrosshair(s_popMapOverview.renderer);
            /* The fill reads the fog memory, the local tank and the
               per-frame entity lists straight out of the ClientSim, and the
               host server's timer thread writes into those as it dispatches
               a tick to in-process subscribers. The main view's draw takes
               the same lock around the same kind of read in winbolo.c.
               Nothing is held on entry — winbolo.c releases before calling
               the pump, and nothing inside the fill takes a lock of its
               own — so there is no ordering here to invert. The two
               texture-ensure calls above build from assets and touch no sim
               state, so they stay outside.

               Only the fill is under the lock. The render draws from the
               snapshot after the release, so its render-target switches and
               the flushes they force never hold up the server's tick. */
            clientMutexWaitFor();
            clientSimFillOverviewSnapshot(cs, s_overviewSnapshot);
            clientMutexRelease();
            overviewViewRenderOffscreen(s_overviewView,
                                        s_popMapOverview.renderer,
                                        ovTiles, s_overviewTilesScale,
                                        s_overviewSprites, s_overviewAtlas,
                                        ovCross,
                                        s_popMapOverview.width,
                                        s_popMapOverview.height,
                                        s_overviewSnapshot, false);
        }
        if (popOutBeginFrame(&s_popMapOverview)) {
            /* The map fills the window edge to edge: the image is exactly
               DisplaySize, so the usual window padding would push it into a
               scrollbar. */
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            popOutBeginContent();
            ImGui::PopStyleVar();
            renderMapOverviewContent(cs);
            popOutEndContent(&s_popMapOverview);
            popOutEndFrame(&s_popMapOverview);
        }

        /* Each script's scenario panel that the player popped out. */
        renderScenarioPanelPopOuts(cs);

        ImGui::SetCurrentContext(mainCtx);
    }

    /* Apply deferred zoom change after the frame is fully rendered.
       windowZoomChange reconfigures the live renderer in place, so it
       must not run while we are mid-frame. */
    if (s_pendingZoom != 255) {
        BYTE zoom = s_pendingZoom;
        bool fromResize = s_pendingZoomFromResize;
        s_pendingZoom = 255;
        s_pendingZoomFromResize = false;
        /* Suppress auto-switch to Custom for fixed mode changes */
        if (zoom != ZOOM_FACTOR_CUSTOM) {
            s_suppressAutoCustom = true;
        }
        /* Save window position if this came from a resize snap */
        int savedX = 0, savedY = 0;
        if (fromResize && s_window) {
            SDL_GetWindowPosition(s_window, &savedX, &savedY);
        }
        windowZoomChange(zoom, fromResize);
        /* Restore position after zoom change if from resize snap */
        if (fromResize) {
            SDL_Window *win = sdl3DrawGetWindow();
            if (win) {
                SDL_SetWindowPosition(win, savedX, savedY);
            }
        }
        /* Clear suppress flag now that zoom change is complete */
        s_suppressAutoCustom = false;
    }

    /* Apply the deferred full screen change, after the frame for the same
       reason as the zoom above — the settings tab that asks for it renders
       mid-frame.  In a game this goes through the in-window map view, the one
       path the File menu and the macOS menu bar use as well, or through the
       window where the server withholds the map (fullScreenActionNow). */
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    /* The Settings Window group's kind of full screen, set on the window
       before the flag below so that full screen goes straight to it. */
    imguiDisplayModeApplyPending();
#endif
    if (s_pendingFullScreen >= 0) {
        bool want = (s_pendingFullScreen != 0);
        s_pendingFullScreen = -1;
        if (tabletFullScreenOffered()) {
            /* The choice is the flag itself here, and the map follows it.
               Turned on in a game, the map comes up so the change shows;
               turned off, a map that is up stays up, back in the square. */
            windowFullScreenChoose(want);
            if (want && s_overviewWasRunning) sdl3ImguiShowOverviewInWindow(true);
        } else if (cs != nullptr && clientSimIsRunning(cs) &&
                   fullScreenActionNow(cs) == FULLSCREEN_KEY_WINDOW) {
            /* A game whose server withholds the map (classic mode): the
               map would refuse to open, so the tick moves the window, the
               same as Alt+Enter does here. */
            windowFullScreenChoose(want);
        } else {
            sdl3ImguiShowOverviewInWindow(want);
        }
    }

    /* Initialise WBN popup state on first settings open */
    if (s_showSettings && !s_wbnInitialised) {
        s_wbnInitialised = true;
        imguiWinbolonetReset();
    }
    if (!s_showSettings) {
        s_wbnInitialised = false;
    }
}

void sdl3ImguiSetExtraRenderCallback(sdl3ImguiExtraRenderFn fn) {
    s_extraRenderFn = fn;
}

void sdl3ImguiSetDialogFrameWait(void (*fn)(void)) {
    /* Read by dialogFrameCapEnd on the desktop. This file is also built for
       Android, iOS and the web, where nothing calls this and the pointer
       stays null. */
    g_dialogFrameEndWait = fn;
}

void sdl3ImguiShowSysInfo(bool open) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    if (!uiModeIsTablet()) {
        /* While the overview owns the game window the panel opens in-window,
           the way the menu item does: a pop-out would land behind the map. */
        if (sdl3DrawIsOverviewInWindow()) {
            if (open && !s_showSysInfo) sysInfoGraphReset();
            s_showSysInfo = open;
            return;
        }
        if (open) {
            if (!s_popSysInfo.open) {
                sysInfoGraphReset();
                popOutCreate(&s_popSysInfo, langGetText(STR_DLGSYSINFO_TITLE), 440, 600, 0);
            }
        } else {
            if (s_popSysInfo.open) popOutHide(&s_popSysInfo);
        }
        return;
    }
#endif
    if (open && !s_showSysInfo) sysInfoGraphReset();
    s_showSysInfo = open;
}
bool sdl3ImguiIsSysInfoOpen(void) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    /* Reports the in-window panel while the overview owns the window, matching
       where sdl3ImguiShowSysInfo puts it. The macOS menu toggles these items
       with Show(!IsOpen()) and draws their checkmarks from the same answer, so
       reading the pop-out here would leave them open-only. */
    if (!uiModeIsTablet())
        return sdl3DrawIsOverviewInWindow() ? s_showSysInfo : s_popSysInfo.open;
#endif
    return s_showSysInfo;
}

float sdl3ImguiGetUiScale(void) {
    return s_uiScale;
}
void sdl3ImguiShowNetInfo(bool open) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    if (!uiModeIsTablet()) {
        /* In-window while the overview owns the window — see
           sdl3ImguiShowSysInfo. */
        if (sdl3DrawIsOverviewInWindow()) {
            if (open && !s_showNetInfo) pingGraphReset();
            s_showNetInfo = open;
            return;
        }
        if (open) {
            if (!s_popNetInfo.open) {
                pingGraphReset();
                popOutCreate(&s_popNetInfo, langGetText(STR_DLGNETINFO_TITLE), 360, 420, 0);
            }
        } else {
            if (s_popNetInfo.open) popOutHide(&s_popNetInfo);
        }
        return;
    }
#endif
    if (open && !s_showNetInfo) pingGraphReset();
    s_showNetInfo = open;
}
bool sdl3ImguiIsNetInfoOpen(void) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    /* In-window while the overview owns the window — see
       sdl3ImguiIsSysInfoOpen. */
    if (!uiModeIsTablet())
        return sdl3DrawIsOverviewInWindow() ? s_showNetInfo : s_popNetInfo.open;
#endif
    return s_showNetInfo;
}
void sdl3ImguiShowGameInfo(bool open) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    if (!uiModeIsTablet()) {
        /* In-window while the overview owns the window — see
           sdl3ImguiShowSysInfo. */
        if (sdl3DrawIsOverviewInWindow()) {
            s_showGameInfo = open;
            return;
        }
        if (open) {
            if (!s_popGameInfo.open) {
                popOutCreate(&s_popGameInfo, langGetText(STR_DLGGAMEINFO_TITLE), 320, 200, 0);
            }
        } else {
            if (s_popGameInfo.open) popOutHide(&s_popGameInfo);
        }
        return;
    }
#endif
    s_showGameInfo = open;
}
bool sdl3ImguiIsGameInfoOpen(void) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    /* In-window while the overview owns the window — see
       sdl3ImguiIsSysInfoOpen. */
    if (!uiModeIsTablet())
        return sdl3DrawIsOverviewInWindow() ? s_showGameInfo : s_popGameInfo.open;
#endif
    return s_showGameInfo;
}
void sdl3ImguiShowSendMsg(bool open) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    if (!uiModeIsTablet()) {
        if (uiShouldUseControllerMode()) {
            /* Controller: the simplified modal (renderCtrlSendMsg).  The
               pop-out is a separate OS window with its own ImGui context that
               receives no controller input — Steam-nav B/Escape feeds only the
               main context and gamepad SDL events aren't routed to pop-outs —
               so a pad user could open it but never close it. */
            if (open) {
                s_pendingCtrlSendMsg = true;
            } else {
                s_showCtrlSendMsg = false;
            }
        } else if (sdl3DrawIsOverviewInWindow()) {
            /* In-window while the overview owns the window — see
               sdl3ImguiShowSysInfo. */
            s_showSendMsg = open;
            if (open) {
                s_sendMsgFocusInput = true;
                s_closeMenuPopups = true;
            }
        } else {
            /* Mouse/keyboard desktop: the draggable pop-out window.  Opening
               an already-open pop-out raises and refocuses it — see
               sendMsgPopOutShow. */
            if (open) {
                sendMsgPopOutShow();
            } else {
                if (s_popSendMsg.open) popOutHide(&s_popSendMsg);
            }
        }
        return;
    }
#endif
    s_showSendMsg = open;
    if (open) {
        /* No cooldown reset here — see sendMsgPopOutShow. s_sendMsgCooldownEnd
           is set only by an actual send and cleared only by time, so reopening
           the panel cannot shorten SEND_MSG_WAIT_MS. */
        s_sendMsgFocusInput = true;
        s_closeMenuPopups = true;
#if BOLO_MOBILE
        /* The touch layout has room for one panel at a time; the iPad's
           desktop layout keeps the others open, as the desktop does. */
        if (uiModeIsTablet()) {
            s_showSettings = false;
            s_showPlayersPanel = false;
        }
#endif
    }
}

/* What Ctrl/Cmd+M does, for every desktop entry point that carries that
 * shortcut — the key handler here and the macOS menu item.
 *
 * It opens and never closes. The pop-out is a separate OS window usually
 * sitting behind the game, the key press lands on the main window, and a
 * player pressing it means "bring the message box forward" — see
 * sendMsgPopOutShow. The in-window panel the full screen map draws works the
 * same way: a click on the map leaves it on screen without the focus, and the
 * press puts the focus and the caret back in its box. The close box or Escape
 * is the way out of either. */
void sdl3ImguiSendMsgShortcut(void) {
    sdl3ImguiShowSendMsg(true);
}

/* What a click on the macOS menu bar's Players > Send Message item does. The
 * item carries a tick, so a click on it while the in-window panel is open
 * closes the panel, as the in-window Players menu's item does. Against the
 * pop-out the click raises it and never closes it, as Ctrl/Cmd+M does. */
void sdl3ImguiSendMsgMenuItem(void) {
    if (panelsStandInForPopOuts() && s_showSendMsg) {
        sdl3ImguiShowSendMsg(false);
        return;
    }
    sdl3ImguiShowSendMsg(true);
}

bool sdl3ImguiIsSendMsgOpen(void) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    /* Reports the in-window panel while the overview owns the window, matching
       where sdl3ImguiShowSendMsg puts it — see sdl3ImguiIsSysInfoOpen. */
    if (!uiModeIsTablet())
        return sdl3DrawIsOverviewInWindow() ? s_showSendMsg : s_popSendMsg.open;
#endif
    return s_showSendMsg;
}
/* The overview has no in-window twin, so in tablet mode there is nothing to
 * show and nothing to report open. On the web mapOverviewOpen and
 * mapOverviewClose act on the window inside the canvas. */
void sdl3ImguiShowMapOverview(bool open) {
#if !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    if (!uiModeIsTablet()) {
        if (open) mapOverviewOpen(); else mapOverviewClose();
        return;
    }
#endif
    (void)open;
}
bool sdl3ImguiIsMapOverviewOpen(void) {
#ifdef __EMSCRIPTEN__
    if (!uiModeIsTablet()) return s_showMapOverviewPanel;
#elif !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    if (!uiModeIsTablet()) return s_popMapOverview.open;
#endif
    return false;
}
/* The in-window mode is a desktop-window mode, so tablet has nothing to show
 * and nothing to report active. Mobile is the exception: it has no pop-out, so
 * the in-window map is its one overview, drawn inside the tablet layout's game
 * view (sdl3draw.c) and opened from the tablet overlay's map button. */
void sdl3ImguiShowOverviewInWindow(bool active) {
#if BOLO_MOBILE
    overviewInWindowChoose(active);
#else
    if (!uiModeIsTablet()) {
        overviewInWindowChoose(active);
        return;
    }
    (void)active;
#endif
}
/* The one full screen command, shared by Alt+Enter and the macOS Window menu
 * so the two routes cannot go separate ways. In a game it is the full screen
 * map, which carries the window full screen with it; outside one there is no
 * map to show, so it is the plain app full screen flag. So is a game whose
 * server withholds the map (classic mode): a full screen lobby leaves the
 * window full screen there, and the key must still be able to take it back
 * to windowed (fullscreen_key.h). */
void sdl3ImguiToggleFullScreen(struct ClientSim *cs) {
    switch (fullScreenActionNow(cs)) {
    case FULLSCREEN_KEY_MAP:
        sdl3ImguiShowOverviewInWindow(!sdl3ImguiIsOverviewInWindowOpen());
        break;
    case FULLSCREEN_KEY_WINDOW:
        windowFullScreenChoose(!gameFrontFullScreen);
        break;
    case FULLSCREEN_KEY_NOTHING:
        break;
    }
}
bool sdl3ImguiIsOverviewOffered(void) {
    return !overviewSuppressed();
}
bool sdl3ImguiIsOverviewInWindowOpen(void) {
#if BOLO_MOBILE
    return sdl3DrawIsOverviewInWindow();
#else
    /* Under the 3D view the frame is up for the view's sake, so the map's own
       state is the full screen choice it would come back to. */
    if (sdl3DrawIsScene3d()) return gameFrontFullScreen;
    if (!uiModeIsTablet()) return sdl3DrawIsOverviewInWindow();
    return false;
#endif
}
void sdl3ImguiShowSettings(void) {
    s_showSettings = !s_showSettings;
    if (s_showSettings) {
        s_closeMenuPopups = true;
        imguiSettingsSeedPlayerName();
#if BOLO_MOBILE
        if (uiModeIsTablet()) {  /* one panel at a time on the touch layout */
            s_showSendMsg = false;
            s_showPlayersPanel = false;
        }
#endif
    }
}
void sdl3ImguiOpenSettings(void) {
    if (!s_window) {
        /* No game: the panel is drawn only in one, so setting the flag now
           would pop it up when the next game starts. The macOS Preferences
           item stays in the menu bar after a game, so it gets here. On the
           welcome screen that item opens the welcome screen's Settings. */
        if (gameFrontIsAtWelcome()) gameFrontRequestTransition(openSettings);
        return;
    }
    if (s_showSettings) {
        s_settingsRaise = true;
        s_closeMenuPopups = true;
        return;
    }
    sdl3ImguiShowSettings();
}
/* The in-game Settings panel, opened or brought forward, on its 3D tab. */
extern "C" void sdl3ImguiOpenSettings3dTab(void) {
    s_settingsWant3dTab = true;
    sdl3ImguiOpenSettings();
}
extern "C" void sdl3ImguiShowAbout(void) {
    aboutPopupOpen();
}
extern "C" void sdl3ImguiShowChangeName(void) {
    s_showChangeName = true;
}
extern "C" void sdl3ImguiSetZoom(int zoom) {
    s_pendingZoom = (BYTE)zoom;
}
extern "C" void sdl3ImguiSetMessageLabelLen(ClientSim *cs, int len) {
    windowSetMessageLabelLen(cs, (labelLen)len);
}
extern "C" void sdl3ImguiSetTankLabelLen(ClientSim *cs, int len) {
    windowSetTankLabelLen(cs, (labelLen)len);
}

/* Brain-control trampolines for the macOS native Brains menu.
 * Encapsulate the luaBrain/mlBrain split + s_brainSettings ownership so
 * the .mm shim stays data-driven (via MacMenuState) and doesn't need to
 * link against the brain handler. Mirrors the in-window Brains menu at
 * renderMenuBar() above. */
extern "C" void sdl3ImguiStopBrain(void) {
    if (luaBrainIsRunning()) {
        luaBrainStop();
        mlBrainStopSingleton();
    }
}
extern "C" void sdl3ImguiStartBrain(int idx, ClientSim *cs) {
    if (idx < 0 || idx >= luaBrainGetNum()) return;
    const char *path = luaBrainGetPath(idx);
    const char *name = luaBrainGetName(idx);
    if (!path) return;
    if (luaBrainGetType(idx) == BRAIN_TYPE_ONNX) {
        mlBrainStartSingleton(path, name ? name : "", cs);
    } else {
        luaBrainStart(path, name ? name : "", cs);
    }
    luaBrainFreeSettings(s_brainSettings);
    s_brainSettings      = nullptr;
    s_brainSettingsCount = 0;
    s_brainSettingsOpen  = false;
}
extern "C" void sdl3ImguiShowBrainSettings(void) {
    luaBrainFreeSettings(s_brainSettings);
    s_brainSettings      = luaBrainGetSettings(&s_brainSettingsCount);
    s_brainSettingsOpen  = true;
    s_closeMenuPopups    = true;
}
/* The native Brains > Info Overlay rows: the same toggle the in-window
 * checkbox makes (renderScnPanelMenuItems). owner is the script's position
 * on the round's list, the row's tag, or SCN_TEXT_OWNER for the Scenario
 * Text window's row. */
extern "C" void sdl3ImguiToggleScnPanelShown(int owner) {
    if (owner == SCN_TEXT_OWNER) {
        scnTextSetShown(!gameFrontScnTextShown);
        return;
    }
    if (owner < 0 || owner >= SCN_PANEL_OWNERS) return;
    if (!s_scnViews[owner].keyed) return;
    scnPanelSetShown(owner, !s_scnViews[owner].shown);
}

/* Is the players panel on screen in ANY of its forms? The desktop pop-out
 * and the in-window panel are separate states, and which one a Show() call
 * drives depends on the UI mode — so a caller that tests only one of them is
 * right until the mode changes under it. The menu item and the keyboard
 * shortcut both ask this, so they cannot disagree about what to toggle. */
static bool playersPanelShown(void) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    if (s_popPlayers.open) return true;
#endif
    return s_showPlayersPanel;
}

void sdl3ImguiShowPlayersPanel(bool open) {
    /* Closing closes BOTH forms, whatever mode we are in. Opening still picks
     * one by mode below, but a close that picked one could strand the other:
     * a pop-out opened in mouse mode is still up after a switch to controller
     * mode, where the close path writes only s_showPlayersPanel and returns,
     * leaving a window the menu says is shut. "Put it away" means all of it. */
    if (!open) {
        s_showPlayersPanel = false;
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
        if (s_popPlayers.open) popOutHide(&s_popPlayers);
#endif
        return;
    }
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    /* Mouse/keyboard desktop: the draggable pop-out window.  Controller mode
       stays on the in-window panel — the pop-out has its own ImGui context and
       receives neither gamepad events nor Steam-nav B/Escape, so a pad user
       could open it and never close it (see sdl3ImguiShowSendMsg). */
    if (!uiModeIsTablet() && !uiShouldUseControllerMode()) {
        if (open) {
            /* popOutCreate re-shows and raises a window it made earlier, so
               opening an already-open pop-out raises it.
               Opened at the size the docked panel opens at, so the two agree
               on the room a row needs: the counter columns and the ping fit
               beside a name rather than squeezing it. The numbers are in the
               units popOutCreate is given — window size, not the ImGui
               coordinates the docked panel scales by s_uiScale.
               Resizable so the window can be dragged to another size, which
               is also what leaves it its minimize and maximize boxes. */
            if (popOutCreate(&s_popPlayers, langGetText(STR_DLGPLAYERS_TITLE), 760, 560,
                             SDL_WINDOW_RESIZABLE)) {
                /* The rows draw country flags, which have to be rasterized
                   against this window's own renderer. Idempotent, so the
                   re-show path above costs nothing. */
                flagsCreate(s_popPlayers.renderer);
            }
        } else {
            if (s_popPlayers.open) popOutHide(&s_popPlayers);
        }
        return;
    }
#endif
    s_showPlayersPanel = open;
    if (open) s_closeMenuPopups = true;
#if BOLO_MOBILE
    if (open && uiModeIsTablet()) {  /* one panel at a time on the touch layout */
        s_showSendMsg = false;
        s_showSettings = false;
    }
#endif
}

void sdl3ImguiTogglePlayersPanel(void) {
    sdl3ImguiShowPlayersPanel(!playersPanelShown());
}

void sdl3ImguiTogglePauseGame(ClientSim *cs, bool keyRepeat) {
    const ClientPauseControl pc = pauseControlNow(cs);
    /* A held key equivalent repeats. In a network game the control turns to
       Resume Game as soon as the server's pause arrives, so a repeat could
       send the resume straight after the pause. The single player pause
       keeps its behaviour. */
    if (keyRepeat && pc.network) return;
    pauseControlAct(cs, pc);
}

bool sdl3ImguiGameInputWindowHasFocus(void) {
    if (s_window &&
        (SDL_GetWindowFlags(s_window) & SDL_WINDOW_INPUT_FOCUS)) {
        return true;
    }
    if (s_popMapOverview.open && s_popMapOverview.window &&
        (SDL_GetWindowFlags(s_popMapOverview.window) &
         SDL_WINDOW_INPUT_FOCUS)) {
        return true;
    }
    return false;
}

bool sdl3ImguiWantsKeyboard(void) {
    if (!s_window) return false;
    ImGuiIO &io = ImGui::GetIO();
    ImGuiContext *g = ImGui::GetCurrentContext();

    /* Standing in for a pop-out, these panels must not suspend the game: a
       pop-out is a separate OS window, so the player kept driving with System
       Info up and the OS-focus gate in input.c muted the keys only once the
       pop-out actually took focus. The in-window stand-in has to match, or
       opening one full screen leaves the tank dead to every key with nothing
       on screen saying why. Send Message still suspends while its window has
       the focus (s_sendMsgPanelFocused below), not only while its box holds
       the caret, and clicking back onto the map drops the focus and hands
       the keys back, the way clicking the game window behind the pop-out
       does. The Players panel follows them only without a controller, which
       would steer the tank while navigating its rows (panelsShareKeyboard).

       Everywhere else they keep blocking, unchanged: the tablet panels, and
       the same panels opened from Settings > Session on a desktop or a Deck,
       which are the panel itself rather than a stand-in for anything. */
    bool infoPanelsBlock = !panelsStandInForPopOuts() &&
                           (s_showSysInfo || s_showNetInfo ||
                            s_showGameInfo || s_showSendMsg);
    bool playersPanelBlocks = s_showPlayersPanel && !panelsShareKeyboard();

    InputGateState st;
    st.textInputActive             = io.WantTextInput;
    st.blockingModalOpen           = infoPanelsBlock || playersPanelBlocks ||
                                     s_sendMsgPanelFocused ||
                                     s_showSettings || s_brainSettingsOpen ||
                                     (sdl3DrawScene3dPreparing() &&
                                      !sdl3DrawScene3dPrepareUnderBar());
    /* Every popup currently on the stack is blocking (menu-bar dropdowns and
       the password / change-name / key-setup / pause / quick-chat modals).
       The transient notifications — alliance request and vote widgets — are
       plain Begin() windows, not popups, so they never land here. */
    st.menuOpen                    = (g && g->OpenPopupStack.Size > 0);
    st.allianceNotificationVisible = s_allianceVisible;  /* never suspends */
    st.voteVisible                 = false;              /* votes never suspend */
    st.appHasFocus                 = true;               /* input.c owns the OS-focus gate */
    st.photoMode                   = sdl3ImguiPhotoModeOn();
    return gameInputSuspended(&st);
}

void sdl3ImguiClearNavFocus(void) {
    s_clearNavFocus = true;
}

void sdl3ImguiNewGame(ClientSim *cs) {
    /* An alliance request still open when the last round ended would come
       back up in this one, and Accept would go to whatever player holds that
       slot now. */
    s_showAllianceOpen = false;
    s_allianceVisible  = false;
    /* The build target is the square a click or Build Now sends the man to,
       and cursor mode may have been left on. */
    buildCursorReset();
    /* A popup's wait for the first look at the map starts again with the
       game. */
    s_popupMapUnseenSince = 0;
    /* The overview panel's copy of the map memory belongs to the last game:
       see sdl3DrawNewGame. */
    overviewSnapshotDestroy(s_overviewSnapshot);
    s_overviewSnapshot = nullptr;
    sdl3ImguiTabletNewGame();
    sdl3DrawNewGame(clientSimGetCurrentBuildSelect(cs));
}

void sdl3ImguiShowAllianceRequest(const char *playerName, unsigned char playerNum) {
    strncpy(s_alliancePlayerName, playerName, sizeof(s_alliancePlayerName) - 1);
    s_alliancePlayerName[sizeof(s_alliancePlayerName) - 1] = '\0';
    s_alliancePlayerNum  = playerNum;
    s_showAllianceOpen   = true;
}

void sdl3ImguiSetPlayer(unsigned char playerNum, const char *name, const char *countryCode) {
    if (playerNum >= MAX_PLAYERS) return;
    strncpy(s_playerName[playerNum], name, sizeof(s_playerName[0]) - 1);
    s_playerName[playerNum][sizeof(s_playerName[0]) - 1] = '\0';
    if (countryCode) {
        s_playerCountry[playerNum][0] = countryCode[0];
        s_playerCountry[playerNum][1] = countryCode[1];
        s_playerCountry[playerNum][2] = '\0';
        WB_LOG_DEBUG(WB_LOG_CAT_GUI, "[FLAGS] sdl3ImguiSetPlayer: player=%d name='%s' country='%s' (0x%02X 0x%02X)", playerNum, name, s_playerCountry[playerNum], (unsigned char)countryCode[0], (unsigned char)countryCode[1]);
    } else {
        s_playerCountry[playerNum][0] = '\0';
        WB_LOG_DEBUG(WB_LOG_CAT_GUI, "[FLAGS] sdl3ImguiSetPlayer: player=%d name='%s' country=NULL", playerNum, name);
    }
    s_playerEnabled[playerNum] = true;
}

/* Two things to know about this getter, neither of them introduced by it.
 *
 * The bound is MAX_PLAYERS, this file's own 16, while the ally-view label
 * passes a tank slot (clientSimGetViewTarget). The two are the same number
 * today, so the check holds by value rather than by name — a MAX_TANKS that
 * ever diverged from it would want MAX_TANKS here instead.
 *
 * The read is unlocked, and s_playerName is written by sdl3ImguiSetPlayer
 * from frontEndSetPlayer, which the sim can reach on the hosted-server timer
 * thread while the render thread is drawing. The other readers of this mirror
 * (the Players menu, the native menu-bar snapshot) already read it the same
 * way; this getter widens that rather than starting it. Locking would be a
 * job for the whole mirror, not for one accessor. */
const char *sdl3ImguiGetPlayerName(unsigned char playerNum) {
    if (playerNum >= MAX_PLAYERS) return "";
    return s_playerName[playerNum];
}

void sdl3ImguiClearPlayer(unsigned char playerNum) {
    if (playerNum >= MAX_PLAYERS) return;
#if defined(WINBOLO_VOICE)
    /* The slot is empty, so nothing of the last occupant's may be carried
     * into it: slots are recycled, and a mute left behind would silence the
     * next joiner here (and their chat, server-side) while the panel showed
     * "muted by you" for a player this client never muted. Hooked here
     * because this is where both frontEndClearPlayer implementations that
     * build voice — desktop and wasm — converge. */
    voiceForgetPlayer((int)playerNum);
#endif
    s_playerName[playerNum][0] = '\0';
    s_playerCountry[playerNum][0] = '\0';
    s_playerEnabled[playerNum] = false;
    s_playerChecked[playerNum] = false;
    s_playerPing[playerNum] = 0;
    s_playerClientType[playerNum] = CLIENT_TYPE_UNKNOWN;
    s_playerFlags[playerNum] = 0;
    /* An alliance request from the player who just left goes with them.
       Left open, Accept would go to whoever takes the seat next. */
    if ((s_allianceVisible || s_showAllianceOpen) &&
        s_alliancePlayerNum == playerNum) {
        s_allianceVisible  = false;
        s_showAllianceOpen = false;
    }
}

void sdl3ImguiUpdatePlayerMeta(unsigned char playerNum, uint16_t ping,
                               uint8_t clientType, uint8_t clientFlags) {
    if (playerNum >= MAX_PLAYERS) return;
    s_playerPing[playerNum] = ping;
    s_playerClientType[playerNum] = clientType;
    s_playerFlags[playerNum] = clientFlags;
}

void sdl3ImguiUpdatePlayerFlags(unsigned char playerNum, uint8_t clientType,
                                uint8_t clientFlags) {
    if (playerNum >= MAX_PLAYERS) return;
    s_playerClientType[playerNum] = clientType;
    s_playerFlags[playerNum] = clientFlags;
}

void sdl3ImguiUpdatePlayerPing(unsigned char playerNum, uint16_t ping) {
    if (playerNum >= MAX_PLAYERS) return;
    s_playerPing[playerNum] = ping;
}

SDL_Texture *sdl3ImguiGetSteamIcon(void) {
    ensureWbnIconsLoaded();
    return s_iconSteam[activeIconSlot()];
}

SDL_Texture *sdl3ImguiSpeakerIconTexture(void) {
    ensureWbnIconsLoaded();
    return s_iconSpeaker[activeIconSlot()];
}

SDL_Surface *sdl3ImguiGetBotIconSurface(bool isAlly) {
    /* Returns the larger rasterization — the only consumer is the
     * tank-label drawer (tank_label.c), which textures it per renderer
     * and scales it to the TTF label height; the 14-px popup texture
     * would alias badly at that size. renderPlayerName / the in-game
     * player menu read the s_iconBotChip* textures directly. */
    ensureWbnIconsLoaded();
    return isAlly ? s_iconBotChipSurfGreen : s_iconBotChipSurfRed;
}

SDL_Surface *sdl3ImguiCreateBotIconSurface(bool isAlly, int size) {
    if (size < 1) return nullptr;
    return imguiLoadSvgIconSurface(isAlly ? "data/ui/bot-cpu-green.svg"
                                          : "data/ui/bot-cpu-red.svg",
                                   size);
}

#if defined(WINBOLO_VOICE)
SDL_Surface *sdl3ImguiCreateMicIconSurface(MicIconGlyph glyph, int size) {
    /* Rasterized to order rather than cached: the game view's mute indicator
     * and the on-map tank labels both draw at a size that follows the window
     * and the HUD's scale, and an icon scaled at draw time loses the barred
     * glyphs' slash, whose gaps are about a unit wide in the SVG's 24-unit
     * viewBox. The caller owns what comes back. */
    const char *path;
    switch (glyph) {
        case MIC_GLYPH_MIC_MUTED:     path = "data/ui/mic-muted.svg";     break;
        case MIC_GLYPH_SPEAKER:       path = "data/ui/speaker.svg";       break;
        case MIC_GLYPH_SPEAKER_MUTED: path = "data/ui/speaker-muted.svg"; break;
        case MIC_GLYPH_MIC:
        default:                      path = "data/ui/mic.svg";           break;
    }
    if (size < MIC_ICON_MIN_PX) size = MIC_ICON_MIN_PX;
    if (size > MIC_ICON_MAX_PX) size = MIC_ICON_MAX_PX;
    return imguiLoadSvgIconWhiteSurface(path, size);
}

/* The next two are inside the voice test because their only caller,
 * tankLabelFactsLive (tank_label_live.c), asks them only for a tank label's
 * voice glyph. */
uint8_t sdl3ImguiPlayerFlags(unsigned char playerNum) {
    if (playerNum >= MAX_PLAYERS) return 0;
    return s_playerFlags[playerNum];
}

bool sdl3ImguiPlayerIsSelf(unsigned char playerNum) {
    if (s_selfPlayerNum == PLAYER_SELF_UNKNOWN) return false;
    return playerNum == s_selfPlayerNum;
}
#endif

bool sdl3ImguiPlayerIsAlly(unsigned char playerNum) {
    if (playerNum >= MAX_PLAYERS) return false;
    return s_playerIsAlly[playerNum];
}

bool sdl3ImguiTankLabelsLong(void) {
    return labelTank == lblLong;
}

bool sdl3ImguiPlayerIsBot(unsigned char playerNum) {
    if (playerNum >= MAX_PLAYERS) return false;
    return (s_playerFlags[playerNum] & PLAYER_FLAG_BOT) != 0;
}

bool sdl3ImguiPlayerCountry(unsigned char playerNum, char out[3]) {
    out[0] = '\0';
    if (playerNum >= MAX_PLAYERS || !s_playerEnabled[playerNum]) return false;
    char c0 = (char)tolower((unsigned char)s_playerCountry[playerNum][0]);
    char c1 = (char)tolower((unsigned char)s_playerCountry[playerNum][1]);
    if (c0 < 'a' || c0 > 'z' || c1 < 'a' || c1 > 'z') return false;
    if (c0 == 'x' && c1 == 'x') return false;
    out[0] = c0;
    out[1] = c1;
    out[2] = '\0';
    return true;
}

SDL_Texture *sdl3ImguiGetPlatformIcon(uint8_t clientType) {
    ensurePlatformIconsLoaded();
    if (clientType >= CLIENT_TYPE_COUNT) return nullptr;
    return s_iconPlatform[activeIconSlot()][clientType];
}

/* Gold tint for supporters; white = no tint (passthrough). */
static const ImVec4 SUPPORTER_TINT = ImVec4(1.00f, 0.84f, 0.20f, 1.00f);
static const ImVec4 NO_TINT        = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);

static const char *platformName(uint8_t ct) {
    static const langid ids[CLIENT_TYPE_COUNT] = {
        0, STR_PLATFORM_WINDOWS, STR_PLATFORM_LINUX, STR_PLATFORM_MACOS,
        STR_PLATFORM_IOS, STR_PLATFORM_ANDROID, STR_PLATFORM_STEAMDECK,
        STR_PLATFORM_WEB
    };
    if (ct == 0 || ct >= CLIENT_TYPE_COUNT) return "";   /* CLIENT_TYPE_UNKNOWN -> no name */
    return langGetText(ids[ct]);
}

static int countryNameCmp(const void *key, const void *elem) {
    return strcmp((const char *)key, ((const CountryNameEntry *)elem)->code);
}

bool drawCountryFlagWithTip(const char *countryCode) {
    if (!countryCode || countryCode[0] == '\0' || countryCode[1] == '\0')
        return false;
    char up[3] = { (char)toupper((unsigned char)countryCode[0]),
                   (char)toupper((unsigned char)countryCode[1]), '\0' };
    if (up[0] == 'X' && up[1] == 'X') return false;        /* sentinel */
    SDL_Texture *flagTex = flagsGetTextureFor(activeRenderer(), countryCode);
    if (!flagTex) return false;
    float flagW = 0.0f, flagH = 0.0f;
    sdl3ImguiFlagSize(&flagW, &flagH);
    ImGui::Image((ImTextureID)flagTex, ImVec2(flagW, flagH));
    if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) {
        const CountryNameEntry *e = (const CountryNameEntry *)bsearch(
            up, kCountryNames, K_COUNTRY_NAMES_SIZE,
            sizeof(kCountryNames[0]), countryNameCmp);
        if (e) ImGui::SetTooltip("%s", langGetText(e->id));
        else   ImGui::SetTooltip("%s", up);   /* fall back to uppercase code */
    }
    return true;
}

/* The plain form: every choice at its default, which is what the lobby, the
 * recap and the spectator list all want. */
void renderPlayerName(const char *name, uint8_t flags, uint8_t clientType,
                      const char *countryCode, bool showCountry) {
    renderPlayerNameEx(name, flags, clientType, countryCode, showCountry, NULL);
}

void renderPlayerNameEx(const char *name, uint8_t flags, uint8_t clientType,
                        const char *countryCode, bool showCountry,
                        const RenderPlayerNameOpts *opts) {
    ensurePlatformIconsLoaded();
    ensureWbnIconsLoaded();
    const int   iconSlot = activeIconSlot();
    /* One size for every badge in the run, read once so the platform icon,
     * the shield and the Steam mark cannot drift apart. */
    const float iconPx   = sdl3ImguiWbnIconPx();
    /* opts is optional, so read both choices once here and let the rest of
     * the function work from plain locals. */
    const bool botIsAlly = opts && opts->botIsAlly;
    const bool keepY     = opts && opts->keepIconY;
    /* SameLine puts the cursor back on the LINE's top. That is right for
     * every caller that starts its run there, which is all of them but one:
     * the players panel centres the run inside a row taller than the icons,
     * and on the line's top the first icon sits on the row's midline while
     * the rest snap above it.
     *
     * Asked for per call rather than made the rule, because the rule is not
     * free: restoring the caller's y also moves the icons for the lobby, the
     * recap and the mobile list, all of which share this function. Those are
     * not this change's to move. Only the panel asks. */
    const float iconY  = ImGui::GetCursorPosY();
    auto sameLineKeepY = [keepY, iconY]() {
        ImGui::SameLine();
        if (keepY) ImGui::SetCursorPosY(iconY);
    };
    /* The red chip is the default because it is what a caller that knows
     * nothing about alliances should show. */
    SDL_Texture *botChip = botIsAlly ? s_iconBotChipGreen[iconSlot]
                                     : s_iconBotChipRed[iconSlot];
    if ((flags & PLAYER_FLAG_BOT) && botChip) {
        /* Bot slot: the chip stands in for the platform badge — a computer
         * player runs on no platform worth naming — and the WBN/Steam badges
         * are skipped, a bot being neither. The chip and not a brain: the
         * lobby already marks its bot rows with this same glyph, and one
         * game should not have two symbols for the same thing. */
        /* Drawn as authored, with no tint: these two files carry their own
         * colours and the green and red ones are separate artwork, not one
         * shape recoloured. */
        ImGui::Image((ImTextureID)botChip, ImVec2(iconPx, iconPx));
        imguiHelpTooltip(langGetText(STR_PLAYER_TIP_AI));
        sameLineKeepY();
    } else {
        SDL_Texture *platTex = sdl3ImguiGetPlatformIcon(clientType);
        if (platTex) {
            ImVec4 tint = (flags & PLAYER_FLAG_SUPPORTER) ? SUPPORTER_TINT : NO_TINT;
            /* ImGui 1.91.9+ removed tint_col from Image(); ImageWithBg takes
             * (size, uv0, uv1, bg_col, tint_col) - bg transparent. */
            ImGui::ImageWithBg((ImTextureID)platTex,
                               ImVec2(iconPx, iconPx),
                               ImVec2(0, 0), ImVec2(1, 1),
                               ImVec4(0, 0, 0, 0), tint);
            if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) {
                const char *plat = platformName(clientType);
                if (flags & PLAYER_FLAG_SUPPORTER) {
                    MessageArgs args = {};
                    SDL_snprintf(args.string1, sizeof(args.string1), "%s", plat);
                    ImGui::SetTooltip("%s", langGetTextFmt(STR_PLAYER_TIP_SUPPORTER_FMT, &args));
                } else {
                    ImGui::SetTooltip("%s", plat);
                }
            }
            sameLineKeepY();
        }

        if (flags & PLAYER_FLAG_WBN_VERIFIED) {
            /* Vector shield (crisp at this size); gold for supporters, white
             * otherwise — same scheme as the platform icon above. */
            ImVec4 tint = (flags & PLAYER_FLAG_SUPPORTER) ? SUPPORTER_TINT : NO_TINT;
            imguiShieldBadge(iconPx, ImGui::GetColorU32(tint));
            imguiHelpTooltip(langGetText(STR_PLAYER_TIP_WBN_VERIFIED));
            sameLineKeepY();
        }
        if ((flags & (PLAYER_FLAG_WBN_STEAM_LINKED | PLAYER_FLAG_STEAM_BUILD)) && s_iconSteam[iconSlot]) {
            ImVec4 tint = (flags & PLAYER_FLAG_SUPPORTER) ? SUPPORTER_TINT : NO_TINT;
            ImGui::ImageWithBg((ImTextureID)s_iconSteam[iconSlot],
                               ImVec2(iconPx, iconPx),
                               ImVec2(0, 0), ImVec2(1, 1),
                               ImVec4(0, 0, 0, 0), tint);
            imguiHelpTooltip(langGetText((flags & PLAYER_FLAG_WBN_STEAM_LINKED)
                                         ? STR_PLAYER_TIP_STEAM_LINKED
                                         : STR_PLAYER_TIP_STEAM_BUILD));
            sameLineKeepY();
        }
    }
    /* Icon-only mode: a NULL/empty name skips the text and trailing
     * country flag so callers can use this helper to render just the
     * WBN/Steam badges (the lobby table and players panel both render
     * the name via their own widgets — Selectable/TextColored — and
     * only need the badge sequence from here). */
    if (name && name[0] != '\0') {
        ImGui::TextUnformatted(name);
        if (showCountry && countryCode && countryCode[0] != '\0' &&
            !(countryCode[0] == 'X' && countryCode[1] == 'X' &&
              countryCode[2] == '\0') &&
            flagsGetTextureFor(activeRenderer(), countryCode)) {
            ImGui::SameLine();
            drawCountryFlagWithTip(countryCode);
        }
    }
}

#if defined(WINBOLO_VOICE)
/* Draws the icon again over the bottom of itself, as far up as the fill it
 * is given: the dim glyph underneath is the shape, the tinted redraw over
 * the bottom of it is the fill. Source rows and destination rows are cut
 * together, so the fill takes the glyph's own shape rather than sitting over
 * it as a rectangle — the same way the game view's own microphone indicator
 * draws its capture level.
 *
 * How far up, and in what colour, is the caller's to say. A player who is
 * talking fills the speaker with their decoded level; a player muted here
 * fills the barred speaker with micTalkPulse(), because nothing arrives from
 * them to measure.
 *
 * Call it straight after the widget that drew the icon: the rect comes from
 * that item, and this only adds to the draw list, so the cell is exactly the
 * size an unfilled icon is and the row cannot move.
 *
 * One fill and no peak band above it — voiceGetPlayerLevel already returns
 * the held peak, and at this icon size a band would be a pixel or two. The
 * game view has both because it draws at 32-43 px.
 *
 * Never runs on the local player's own row from a decoded level: the talking
 * map carries no self bit, so the caller's talking branch is unreachable
 * there. That row is filled all the same, from this client's own capture
 * level, which is what the game view's indicator draws from too. */
static void micDrawLevelFill(SDL_Texture *micTex, float level, ImVec4 tint) {
    if (level <= 0.0f) return;
    if (level > 1.0f) level = 1.0f;   /* over 1 would sample off the texture */

    ImVec2 mn  = ImGui::GetItemRectMin();
    ImVec2 mx  = ImGui::GetItemRectMax();
    float  top = mx.y - (mx.y - mn.y) * level;
    ImGui::GetWindowDrawList()->AddImage((ImTextureID)micTex,
                                         ImVec2(mn.x, top), mx,
                                         ImVec2(0.0f, 1.0f - level),
                                         ImVec2(1.0f, 1.0f),
                                         ImGui::GetColorU32(tint));
}

/* How full to draw the glyph for a player who is talking but muted here.
 * There is no level and there cannot be one: the server drops a muted talker
 * before it sends and this client drops them again on arrival, so no audio
 * ever reaches us. The fill is therefore a sweep on the clock rather than a
 * meter, and it says only that they are speaking. */
static float micTalkPulse(void) {
    /* Reduced to one period in double before it is narrowed: ImGui's clock
     * is seconds since startup, and a float taken straight from it would
     * coarsen into steps once a client had been up for days. */
    double periods = ImGui::GetTime() / (double)MIC_PULSE_PERIOD_SEC;
    float  phase   = (float)(periods - (double)(long long)periods);
    /* A raised cosine: slowest at the top and the bottom of the sweep and
     * quickest between them, so it swells and falls instead of ramping to a
     * corner and snapping back. */
    float  wave    = 0.5f - 0.5f * ImCos(phase * 2.0f * IM_PI);
    return MIC_PULSE_FLOOR + (1.0f - MIC_PULSE_FLOOR) * wave;
}

void renderPlayerMicCell(ClientSim *cs, int playerNum, uint8_t clientFlags,
                         PlayerBitMap talkingMap, bool isSelf, float size,
                         bool inLobby) {
    ensureWbnIconsLoaded();
    const int iconSlot = activeIconSlot();

    /* Resolved in precedence order: muting someone is this client's own
     * doing, so it outranks whatever their microphone is doing — you have to
     * be able to see that you muted them, and to undo it, whatever their
     * state. */
    bool mutedByMe = voiceIsPlayerMuted(playerNum);
    bool hasMic    = (clientFlags & PLAYER_FLAG_HAS_MIC) != 0;
    bool selfMuted = (clientFlags & PLAYER_FLAG_VOICE_MUTED) != 0;
    bool talking   = (talkingMap & ((PlayerBitMap)1u << playerNum)) != 0;
    bool isBot     = (clientFlags & PLAYER_FLAG_BOT) != 0;

    /* The own row renders from local truth: s_playerFlags[] is only ever
       written from server-published state, so a click would not move the icon
       until it round-tripped, and never at all on a connection that carries no
       voice. */
    if (isSelf) selfMuted = voiceIsSelfMuted();
    /* Voice switched off here also clears PLAYER_FLAG_HAS_MIC, so without
       this the own row would say there is no microphone when the reason is
       the setting. Local truth, like selfMuted above. */
    bool voiceOff = isSelf && !voiceIsEnabled();

    if (!inLobby && !isSelf && !hasMic && !mutedByMe) {
        /* In game, a remote player who has no microphone is not worth a
         * glyph — the state never changes and the row is read at a glance.
         * The cell still holds its width, or the name and ping shift
         * between rows. Muted by this client is checked first and still
         * draws, so a player you muted stays visible and clickable. */
        ImGui::Dummy(ImVec2(size, size));
        return;
    }

    /* The shape says which end the state belongs to. A speaker for the
     * states about playback here — idle, talking, and muted by this client,
     * which is what the click changes — and a microphone for the two about
     * capture at the other end. Every state on the own row is about this
     * client's own capture, so that row stays on microphones. */
    SDL_Texture *micTex;
    ImVec4       micTint;
    langid       micTip;
    bool         micLevelFill = false;
    bool         micPulseFill = false;
    bool         micInputFill = false;
    if (mutedByMe) {
        /* Their voice never arrives, so the server's own set of who is
         * talking is the only thing that can say they are speaking. It is
         * empty in a running game by design — voice there is alliance-only
         * and publishing the set would say that an enemy is talking — so
         * this lights in the lobby and the countdown and nowhere else. */
        bool mutedTalking = (clientSimGetVoiceTalkingMap(cs) &
                             ((PlayerBitMap)1u << playerNum)) != 0;
        micTex  = s_iconSpeakerMuted[iconSlot];
        micTint = mutedTalking ? MIC_TINT_MUTED_DIM : MIC_TINT_MUTED;
        micTip  = mutedTalking ? STR_PLAYER_TIP_VOICE_MUTEDBYYOU_TALKING
                               : STR_PLAYER_TIP_VOICE_MUTEDBYYOU;
        micPulseFill = mutedTalking;
    } else if (voiceOff) {
        micTex  = s_iconMicDisabled[iconSlot];
        micTint = MIC_TINT_DIM;
        micTip  = STR_DLGLOBBY_VOICE_OFF;
    } else if (!hasMic) {
        micTex  = s_iconMicOff[iconSlot];
        micTint = MIC_TINT_DIM;
        micTip  = isSelf ? STR_PLAYER_TIP_VOICE_SELF_NOMIC
                         : STR_PLAYER_TIP_VOICE_NOMIC;
    } else if (talking) {
        /* Dim, because the fill drawn over it carries the talking colour:
         * the glyph is the meter, as it is in the game view's own microphone
         * indicator. */
        micTex       = s_iconSpeaker[iconSlot];
        micTint      = MIC_TINT_DIM;
        micTip       = STR_PLAYER_TIP_VOICE_TALKING;
        micLevelFill = true;
    } else if (selfMuted) {
        /* The barred microphone, not the barred speaker: the far end
         * stopped sending, which is theirs to undo, where the barred
         * speaker means this client stopped listening. */
        micTex  = s_iconMicMuted[iconSlot];
        micTint = MIC_TINT_DIM;
        micTip  = isSelf ? STR_PLAYER_TIP_VOICE_SELF_MUTED
                         : STR_PLAYER_TIP_VOICE_SELFMUTED;
    } else {
        /* On the own row the microphone is a meter rather than an idle icon:
         * dim, with this client's capture level filled over it. Green while
         * the frame is actually going out and white while the level is only
         * being measured, so push-to-talk between presses reads as a live
         * microphone that is not sending rather than as silence — the same
         * two colours the game view's own indicator uses. A remote player
         * idle here keeps the flat dim speaker; there is nothing to measure
         * until they speak. */
        micTex  = isSelf ? s_iconMic[iconSlot] : s_iconSpeaker[iconSlot];
        micTint = MIC_TINT_DIM;
        micTip  = isSelf ? STR_PLAYER_TIP_VOICE_SELF
                         : STR_PLAYER_TIP_VOICE_IDLE;
        micInputFill = isSelf;
    }

    /* A bot has no microphone and nothing to play back, so its cell is drawn
     * but not live: the glyph greys out and the click that would mute a
     * player does nothing. Tested here rather than at the two call sites,
     * which both pass flags carrying PLAYER_FLAG_BOT. The early return above
     * needs no pair — it draws a Dummy, which looks the same either way. */
    if (isBot) ImGui::BeginDisabled();
    if (!micTex) {
        /* An SVG that would not load must still hold the column, or
         * the name and ping shift between rows. */
        ImGui::Dummy(ImVec2(size, size));
    } else if (isSelf && (!hasMic || voiceOff)) {
        /* Not clickable without a microphone or with voice off: there is
         * nothing to gate.
         * The clickable branch below toggles a local transmit gate, not
         * the mute the server rejects against yourself. */
        ImGui::ImageWithBg((ImTextureID)micTex, ImVec2(size, size),
                           ImVec2(0, 0), ImVec2(1, 1),
                           ImVec4(0, 0, 0, 0), micTint);
        if (micLevelFill) {
            micDrawLevelFill(micTex, voiceGetPlayerLevel(playerNum),
                             MIC_TINT_TALKING);
        } else if (micPulseFill) {
            micDrawLevelFill(micTex, micTalkPulse(), MIC_TINT_MUTED);
        } else if (micInputFill) {
            micDrawLevelFill(micTex, voiceGetInputMeter(),
                             voiceIsTransmitting() ? MIC_TINT_TALKING
                                                   : MIC_TINT_NORMAL);
        }
        imguiHelpTooltip(langGetText(micTip));
    } else {
        char micLabel[64];
        snprintf(micLabel, sizeof(micLabel), "##mic%d", playerNum);
        /* Zero FramePadding so the button is exactly the icon: the
         * default padding would make this cell taller than the
         * Selectable beside it and leave a dead strip in the row. */
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.08f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.15f));
        bool micClicked = ImGui::ImageButton(micLabel, (ImTextureID)micTex,
                                             ImVec2(size, size),
                                             ImVec2(0, 0), ImVec2(1, 1),
                                             ImVec4(0, 0, 0, 0), micTint);
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        /* Still the button's rect: the pops above changed no item. */
        if (micLevelFill) {
            micDrawLevelFill(micTex, voiceGetPlayerLevel(playerNum),
                             MIC_TINT_TALKING);
        } else if (micPulseFill) {
            micDrawLevelFill(micTex, micTalkPulse(), MIC_TINT_MUTED);
        } else if (micInputFill) {
            micDrawLevelFill(micTex, voiceGetInputMeter(),
                             voiceIsTransmitting() ? MIC_TINT_TALKING
                                                   : MIC_TINT_NORMAL);
        }
        imguiHelpTooltip(langGetText(micTip));
        imguiHandOnHover();
        if (micClicked) {
            if (isSelf) {
                /* A local transmit gate — no server round trip, and the
                 * server would reject a mute against yourself anyway.
                 * The state reaches the other players on the next tick,
                 * from the report voice already publishes on change. */
                voiceSetSelfMuted(!voiceIsSelfMuted());
            } else {
                /* Both legs, always: the local one covers the round trip
                 * while the server is being told, and the server is the
                 * authority. Voice only — that player's chat still shows. */
                voiceSetPlayerMuted(playerNum, !voiceIsPlayerMuted(playerNum));
                clientSimNetSendPlayerMute(cs, (BYTE)playerNum, voiceIsPlayerMuted(playerNum));
            }
        }
    }
    if (isBot) ImGui::EndDisabled();
}
#endif

/* One player's smart-ping mute cell for a player row, beside the voice cell.
 * A size x size toggle: click it to hide (mute) or show that player's smart
 * pings for this client, locally and on the server. Independent of the voice
 * mute, so it is not gated on WINBOLO_VOICE and draws in every build. The
 * local player's own row draws a blank of the same size — you always see your
 * own pings and the server rejects a ping-mute against yourself — so the name
 * still starts at the same x on that row.
 *
 * The shape is the ping pie's own centre marker, data/ui/ping/standard.svg —
 * the pin a plain ping puts on the map — so the cell is read against what it
 * silences rather than against a letter. Muted draws standard-muted.svg, the
 * same pin slashed the way mic-muted.svg slashes the microphone, so the two
 * muted states in one row say it the same way. Colour carries it as well as
 * shape, dim when pings are shown and red when they are not, because at a
 * badge's size a diagonal bar is a few pixels and should not be the only
 * thing separating the two. A tooltip names the state either way. */
void renderPlayerPingMuteCell(struct ClientSim *cs, int playerNum, bool isSelf,
                              float size) {
    if (isSelf) {
        ImGui::Dummy(ImVec2(size, size));
        return;
    }

    ensureWbnIconsLoaded();
    bool muted = clientSimIsPingMuted(cs, playerNum);
    SDL_Texture *pingTex = muted ? s_iconPingMuted[activeIconSlot()]
                                 : s_iconPing[activeIconSlot()];
    if (!pingTex) {
        /* An SVG that would not load must still hold the column, or the
         * name and the ping column shift between rows. */
        ImGui::Dummy(ImVec2(size, size));
        return;
    }
    const ImVec4 pingTint = muted ? ImVec4(0.95f, 0.35f, 0.35f, 1.0f)
                                  : ImVec4(0.70f, 0.70f, 0.70f, 1.0f);
    char label[32];
    snprintf(label, sizeof(label), "##ping%d", playerNum);

    /* Zero FramePadding so the button is exactly the icon: the default
     * padding would make this cell taller than the row's other cells and
     * leave a dead strip down the row. The same three transparent button
     * colours the mic cell pushes, so the two sit alike. */
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.08f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.15f));
    bool clicked = ImGui::ImageButton(label, (ImTextureID)pingTex,
                                      ImVec2(size, size),
                                      ImVec2(0, 0), ImVec2(1, 1),
                                      ImVec4(0, 0, 0, 0), pingTint);
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();
    imguiHelpTooltip(langGetText(muted ? STR_PLAYER_TIP_PING_MUTED
                                       : STR_PLAYER_TIP_PING_SHOWN));
    imguiHandOnHover();
    if (clicked) {
        bool nowMuted = !muted;
        /* Both legs: the local one reflects the toggle at once while the
         * server is told, and the server is the authority that stops
         * delivering that player's pings. */
        clientSimSetPingMuted(cs, playerNum, nowMuted);
        clientSimNetSendPlayerPingMute(cs, (BYTE)playerNum, nowMuted);
    }
}

void sdl3ImguiSetPlayerCheckState(unsigned char playerNum, bool isChecked) {
    if (playerNum >= MAX_PLAYERS) return;
    s_playerChecked[playerNum] = isChecked;
}

void sdl3ImguiShowKeySetup(void) {
    /* Hands off to imgui_keysetup.cpp's in-game popup wrapper. */
    imguiKeySetupOpenInGame();
}

/* A check for machines with nobody at them. With WINBOLO_DEBUG_POPOUTS set to
 * a path prefix, a running game leaves 5 seconds with no pop-out open after
 * WINBOLO_DEBUG_SHOTS_AT seconds (6 when unset), then opens the desktop
 * pop-outs one at a time, writes a picture of each as
 * <prefix>-<name>-<round>.bmp and closes it again, for three rounds. All of
 * them are then opened together for WINBOLO_DEBUG_POPOUTS_HOLD seconds (30
 * when unset) and the game quits with them still open. Once a second it
 * prints how many frames the game window drew in that second. */
static void debugPopOutsStep(ClientSim *cs) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    struct Item { const char *name; void (*show)(bool); PopOutWindow *pw; };
    static const Item items[] = {
        { "sysinfo",  sdl3ImguiShowSysInfo,      &s_popSysInfo },
        { "netinfo",  sdl3ImguiShowNetInfo,      &s_popNetInfo },
        { "gameinfo", sdl3ImguiShowGameInfo,     &s_popGameInfo },
        { "sendmsg",  sdl3ImguiShowSendMsg,      &s_popSendMsg },
        { "players",  sdl3ImguiShowPlayersPanel, &s_popPlayers },
        { "overview", sdl3ImguiShowMapOverview,  &s_popMapOverview },
    };
    const int itemCount = (int)(sizeof(items) / sizeof(items[0]));
    const int rounds = 3;
    /* -2 not looked yet, -1 off or finished, 0 waiting, 1 idle, 2 one at a
       time, 3 all open */
    static int state = -2;
    static const char *prefix = nullptr;
    static Uint64 nextAt = 0, secondAt = 0, holdMs = 30000;
    static int frames = 0, step = 0, framesIn = 0;
    if (state == -2) {
        prefix = debugSwitchGet("WINBOLO_DEBUG_POPOUTS");
        if (prefix == nullptr || prefix[0] == '\0') { state = -1; return; }
        const char *hold = debugSwitchGet("WINBOLO_DEBUG_POPOUTS_HOLD");
        if (hold != nullptr && SDL_atof(hold) > 0.0) {
            holdMs = (Uint64)(SDL_atof(hold) * 1000.0);
        }
        state = 0;
    }
    if (state == -1 || cs == nullptr || !clientSimIsRunning(cs)) return;
    Uint64 now = SDL_GetTicks();
    if (state == 0) {
        const char *at = debugSwitchGet("WINBOLO_DEBUG_SHOTS_AT");
        nextAt = now + (Uint64)(((at != nullptr) ? SDL_atof(at) : 6.0) * 1000.0);
        secondAt = now + 1000;
        state = 1;
        return;
    }
    frames++;
    if (now >= secondAt) {
        fprintf(stderr, "debug popouts: %d frames in the last second\n", frames);
        frames = 0;
        secondAt += 1000;
    }
    if (state == 1) {
        if (now < nextAt + 5000) return;
        state = 2;
        step = 0;
        framesIn = -1;
    }
    if (state == 2) {
        const Item &it = items[step % itemCount];
        if (framesIn < 0) {
            it.show(true);
            framesIn = 0;
            nextAt = now + 1500;
            return;
        }
        framesIn++;
        if (s_debugPopOutShot != nullptr) return;   /* the picture is pending */
        if (now < nextAt || framesIn < 30) return;
        if (framesIn < 1000 && !it.pw->open) {
            fprintf(stderr, "debug popouts: %s did not open\n", it.name);
            framesIn = 1000;
            return;
        }
        if (framesIn < 1000) {
            SDL_snprintf(s_debugPopOutShotPath, sizeof(s_debugPopOutShotPath),
                         "%s-%s-%d.bmp", prefix, it.name, step / itemCount);
            s_debugPopOutShot = it.pw;
            framesIn = 1000;   /* taken on the pop-out's next frame */
            return;
        }
        it.show(false);
        step++;
        framesIn = -1;
        if (step >= itemCount * rounds) {
            for (int i = 0; i < itemCount; i++) items[i].show(true);
            fprintf(stderr, "debug popouts: all open\n");
            nextAt = now + holdMs;
            state = 3;
        }
        return;
    }
    if (state == 3 && now >= nextAt) {
        fprintf(stderr, "debug popouts: quitting with the pop-outs open\n");
        state = -1;
        windowSetQuitting();
    }
#else
    (void)cs;
#endif
}

/* A check for machines with nobody at them. With WINBOLO_DEBUG_SHOTS set to
 * a path prefix, a running game writes four pictures of about the same
 * moment and then quits: <prefix>-classic.bmp, and the 3D view with its
 * camera at slide 0, 0.5 and 1 as <prefix>-3d-000.bmp, -050 and -100.
 * WINBOLO_DEBUG_SHOTS_AT is how many seconds into the game the first is
 * taken, 6 when unset. Called just before the frame is presented. */
static bool s_debugShotsGameGone = false;

#if defined(WINBOLO_SCENE3D) && defined(WINBOLO_DEBUG_SWITCHES)
/* The 3D view setting and the camera's slide as the pictures below found
   them. They change both as they go; while they do, the settings file is
   given these (sdl3ImguiDebugViewHeld), and they are put back at the end. */
static bool  s_debugViewHeld       = false;
static bool  s_debugViewSaved3d    = false;
static float s_debugViewSavedSlide = 0.0f;

static void debugViewHold(void) {
    if (s_debugViewHeld) return;
    s_debugViewHeld       = true;
    s_debugViewSaved3d    = gameFrontView3d;
    s_debugViewSavedSlide = gameFrontView3dSlide;
}

static void debugViewRestore(void) {
    if (!s_debugViewHeld) return;
    s_debugViewHeld      = false;
    gameFrontView3d      = s_debugViewSaved3d;
    gameFrontView3dSlide = s_debugViewSavedSlide;
}

bool sdl3ImguiDebugViewHeld(bool *view3d, float *slide) {
    if (!s_debugViewHeld) return false;
    *view3d = s_debugViewSaved3d;
    *slide  = s_debugViewSavedSlide;
    return true;
}
#endif

void sdl3ImguiDebugShots(struct ClientSim *cs) {
    debugPopOutsStep(cs);
#if defined(WINBOLO_SCENE3D) && defined(WINBOLO_DEBUG_SWITCHES)
    struct Step { const char *name; bool view3d; float slide; };
    static const Step stepsClassicFirst[] = {
        { "classic", false, 0.0f },
        { "3d-000",  true,  0.0f },
        { "3d-050",  true,  0.5f },
        { "3d-100",  true,  1.0f },
    };
    /* WINBOLO_DEBUG_SHOTS_CLASSIC_LAST=1 takes the classic picture straight
       after the 3D one from above, the two that are compared square for
       square, and WINBOLO_DEBUG_SHOTS_GAP is the wait before each picture
       after the first in milliseconds, 1500 when unset. */
    static const Step stepsClassicLast[] = {
        { "3d-000",  true,  0.0f },
        { "3d-050",  true,  0.5f },
        { "3d-100",  true,  1.0f },
        { "classic", false, 0.0f },
    };
    static const Step *steps = nullptr;
    static Uint64 gapMs = 1500;
    const int stepCount = 4;
    if (steps == nullptr) {
        const char *last = debugSwitchGet("WINBOLO_DEBUG_SHOTS_CLASSIC_LAST");
        const char *gap  = debugSwitchGet("WINBOLO_DEBUG_SHOTS_GAP");
        steps = (last != nullptr && SDL_strcmp(last, "1") == 0) ? stepsClassicLast
                                                                 : stepsClassicFirst;
        if (gap != nullptr && SDL_atoi(gap) > 0) gapMs = (Uint64)SDL_atoi(gap);
    }
    static int    step     = -2;   /* -2 not looked yet, -1 off or finished */
    static Uint64 nextAt   = 0;
    static int    framesIn = 0;
    static const char *prefix = nullptr;
    /* WINBOLO_DEBUG_LIFE=1 puts two whole rounds in front of the pictures,
       all with the 3D view on: the first game is left by the vote to go back
       to the lobby, whose game starts again by itself; the second is left for
       the menu, which goes straight back to single player; the pictures are
       then of the third game. */
    static int lifeStage = -1;   /* -1 not looked yet; 0, 1 the two games
                                    before the pictures; 2 the pictures */
    /* WINBOLO_DEBUG_STRIP="ms:view,view,..." takes a run of pictures in
       place of the four: one every ms milliseconds from WINBOLO_DEBUG_SHOTS_AT
       on, as <prefix>-s00.bmp, -s01 and so on. Each view is the 3D camera's
       slide for that picture, or c for the classic view; the game is in the
       first one from its start, and changes to the next as each picture is
       written. It shows what the camera does over time and what a change of
       view leaves behind. WINBOLO_DEBUG_STRIP_FRAMES is the fewest frames
       between two pictures, 3 unless set; 1 with a gap of 1 ms writes every
       frame, which shows the frames a change of view goes through. */
    {
        static int stripAt = -2;       /* -2 not looked yet, -1 off or done */
        static const char *strip = nullptr, *stripView = nullptr;
        static Uint64 stripGap = 250, stripNext = 0;
        static int stripWait = 0, stripFrames = 3;
        if (stripAt == -2) {
            const char *frames = debugSwitchGet("WINBOLO_DEBUG_STRIP_FRAMES");
            if (frames != nullptr && SDL_atoi(frames) > 0) stripFrames = SDL_atoi(frames);
            strip  = debugSwitchGet("WINBOLO_DEBUG_STRIP");
            prefix = debugSwitchGet("WINBOLO_DEBUG_SHOTS");
            stripView = (strip != nullptr) ? SDL_strchr(strip, ':') : nullptr;
            if (stripView == nullptr || prefix == nullptr || prefix[0] == '\0') {
                stripAt = -1;
            } else {
                stripGap = (Uint64)SDL_max(SDL_atoi(strip), 1);
                stripView++;
                stripAt = -3;
            }
        }
        if (stripAt != -1) {
            if (cs == nullptr || !clientSimIsRunning(cs)) return;
            Uint64 stripNow = SDL_GetTicks();
            bool classic = (stripView[0] == 'c');
            debugViewHold();
            gameFrontView3d = !classic;
            if (!classic) gameFrontView3dSlide = (float)SDL_atof(stripView);
            if (stripAt == -3) {
                const char *at = debugSwitchGet("WINBOLO_DEBUG_SHOTS_AT");
                stripNext = stripNow + (Uint64)(((at != nullptr) ? SDL_atof(at) : 6.0) * 1000.0);
                /* WINBOLO_DEBUG_RESIZE=WxH gives the window that size for
                   the whole run. */
                const char *resize = debugSwitchGet("WINBOLO_DEBUG_RESIZE");
                int rw = 0, rh = 0;
                if (resize != nullptr && SDL_sscanf(resize, "%dx%d", &rw, &rh) == 2 &&
                    rw > 0 && rh > 0) {
                    SDL_SetWindowSize(s_window, rw, rh);
                }
                stripAt = 0;
                step = -1;
                return;
            }
            stripWait++;
            if (stripNow < stripNext || stripWait < stripFrames) return;
            char stripPath[FILENAME_MAX];
            SDL_snprintf(stripPath, sizeof(stripPath), "%s-s%02d.bmp", prefix, stripAt);
            sdl3DrawDebugDumpTo(stripPath);
            fprintf(stderr, "debug strip: s%02d at %u ms, heading %d\n", stripAt,
                    (unsigned)stripNow, (int)clientSimGetTank256Dir(cs));
            stripAt++;
            stripWait = 0;
            stripNext += stripGap;
            stripView = SDL_strchr(stripView, ',');
            if (stripView == nullptr) {
                stripAt = -1;
                debugViewRestore();
                windowSetQuitting();
            } else {
                stripView++;
            }
            return;
        }
    }
    if (step == -1) return;
    if (step == -4) {
        /* Left a game: the game's teardown (sdl3ImguiCleanup) says when it
           has gone, and the next call here is in the next game. */
        if (!s_debugShotsGameGone) return;
        step = -2;
    }
    s_debugShotsGameGone = false;
    if (cs == nullptr || !clientSimIsRunning(cs)) return;
    Uint64 now = SDL_GetTicks();
    if (step == -3) {
        if (now < nextAt) return;
        if (lifeStage == 0) {
            fprintf(stderr, "debug life: voting to go back to the lobby\n");
            clientSimNetSendGameVoteToggle(cs, GAME_VOTE_KIND_BACK_TO_LOBBY,
                                           GAME_VOTE_TOGGLE_OPEN_ONLY);
        } else {
            fprintf(stderr, "debug life: leaving for the menu\n");
            gameFrontRequestTransition(openSetup);
            windowNewGame();
        }
        lifeStage++;
        step = -4;
        return;
    }
    if (step == -2) {
        prefix = debugSwitchGet("WINBOLO_DEBUG_SHOTS");
        if (prefix == nullptr || prefix[0] == '\0') { step = -1; return; }
        const char *at = debugSwitchGet("WINBOLO_DEBUG_SHOTS_AT");
        double secs = (at != nullptr) ? SDL_atof(at) : 6.0;
        if (secs < 0.5) secs = 0.5;
        if (lifeStage == -1) {
            /* Not in a network game, where the vote would be a real one. */
            const char *life = debugSwitchGet("WINBOLO_DEBUG_LIFE");
            lifeStage = (life != nullptr && SDL_strcmp(life, "1") == 0 &&
                         clientSimIsSinglePlayer(cs)) ? 0 : 2;
        }
        if (lifeStage < 2) {
            fprintf(stderr, "debug life: game %d running\n", lifeStage + 1);
            debugViewHold();
            gameFrontView3d      = true;
            gameFrontView3dSlide = 0.3f;
            nextAt = now + (Uint64)(secs * 1000.0);
            step   = -3;
            return;
        }
        nextAt   = now + (Uint64)(secs * 1000.0);
        step     = 0;
        framesIn = 0;
        debugViewHold();
        gameFrontView3d      = steps[0].view3d;
        gameFrontView3dSlide = steps[0].slide;
        return;
    }
    /* Long enough in each view for it to come up and its camera to settle. */
    framesIn++;
    /* WINBOLO_DEBUG_PICTURE=1 saves the scene as the menu's Save Picture
       does, early in each 3D picture's wait. */
    if (steps[step].view3d && framesIn == 4) {
        const char *picture = debugSwitchGet("WINBOLO_DEBUG_PICTURE");
        if (picture != nullptr && SDL_strcmp(picture, "1") == 0) view3dSavePicture();
    }
    /* WINBOLO_DEBUG_CLICK=x,y puts the pointer at that fraction of the window
       and clicks once in each 3D picture's wait, so the square marker and the
       builder's errand show. */
    if (steps[step].view3d) {
        static float clickX = -1.0f, clickY = -1.0f;
        static bool  clickRead = false;
        if (!clickRead) {
            clickRead = true;
            const char *click = debugSwitchGet("WINBOLO_DEBUG_CLICK");
            if (click != nullptr) SDL_sscanf(click, "%f,%f", &clickX, &clickY);
        }
        /* The click sends the builder, so not in a network game. */
        if (clickX >= 0.0f && clickY >= 0.0f && clientSimIsSinglePlayer(cs)) {
            ImGuiIO &io = ImGui::GetIO();
            /* Every frame: with no real pointer in the window the platform
               layer keeps reporting it as outside. */
            io.AddMousePosEvent(clickX * io.DisplaySize.x,
                                clickY * io.DisplaySize.y);
            if (framesIn == 5) {
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            } else if (framesIn == 7) {
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            }
        }
    }
    static Uint64 stepStart = 0;
    if (framesIn == 3) stepStart = SDL_GetTicksNS();
    if (now < nextAt || framesIn < 12) return;
    /* How long a frame took in this view, for comparing the views' cost. */
    {
        double perFrame = (double)(SDL_GetTicksNS() - stepStart) / 1.0e6 /
                          (double)(framesIn - 3);
        float sceneMs = 0.0f;
        int chunks = 0, models = 0;
        scene3dViewStats(sdl3DrawScene3dView(), &sceneMs, &chunks, &models);
        fprintf(stderr,
                "debug shots: %s %.1f ms a frame over %d frames; the 3D scene "
                "took %.1f ms of the last one (%d chunks, %d models)\n",
                steps[step].name, perFrame, framesIn - 3, (double)sceneMs,
                chunks, models);
    }
    char path[FILENAME_MAX];
    SDL_snprintf(path, sizeof(path), "%s-%s.bmp", prefix, steps[step].name);
    sdl3DrawDebugDumpTo(path);
    step++;
    if (step >= stepCount) {
        step = -1;
        /* The setting goes back to what it was, so the run leaves the
           player's file as it found it. */
        debugViewRestore();
        windowSetQuitting();
        return;
    }
    gameFrontView3d      = steps[step].view3d;
    gameFrontView3dSlide = steps[step].slide;
    /* WINBOLO_DEBUG_RESIZE=WxH gives the window that size before the second
       3D picture and presses the full screen key before the third, so the
       two show the 3D view after each. */
    {
        const char *resize = debugSwitchGet("WINBOLO_DEBUG_RESIZE");
        int rw = 0, rh = 0;
        if (resize != nullptr && SDL_sscanf(resize, "%dx%d", &rw, &rh) == 2 &&
            rw > 0 && rh > 0) {
            if (step == 2) {
                SDL_SetWindowSize(s_window, rw, rh);
            } else if (step == 3) {
                sdl3ImguiToggleFullScreen(cs);
            }
        }
    }
    nextAt   = now + gapMs;
    framesIn = 0;
#else
    (void)cs;
#endif
}

void sdl3ImguiCleanup(void) {
    s_debugShotsGameGone = true;
    /* The System Info window's reading thread: started again when the
       window next asks. */
    gpuUsageShutdown();
    /* Made on the window's renderer, so let go of before it is. */
    lobbyReelDropFade();
    if (!s_window) return;
    /* Runs on return-to-lobby, end-of-game and process exit, so it is the last
       chance to drop the in-window map view: neither the lobby nor the next
       game should inherit it, or a pointer still stuck on the game crosshair.
       Dropping the view is unconditional; the window state that follows is
       overviewInWindowSet's call, and stays full screen while app full screen
       is on. */
#if defined(WINBOLO_SCENE3D)
    view3dGameOver();
#endif
    overviewInWindowSet(false);
    /* And the edge that brings it back has to be rearmed with it. A return to
       the lobby keeps the ClientSim — winbolo.c skips the teardown on that
       path — so clientSimIsRunning never goes false and the per-frame test
       above never sees the not-running-then-running edge that reopens the map.
       Left latched, the second game of a session came up windowed-view inside
       a still-full-screen window, and the pop-out did not come back either. */
    s_overviewWasRunning = false;
    /* The classic screen's touch controls are laid out each frame of a game
       only; their places go with it, so a finger on the next screen is not
       taken for one. */
    if (inputTouchClassicControlsOffered()) {
        inputTouchClearButtons();
        inputTouchSetJoystickZone(0.0f, 0.0f, 0.0f, 0.0f);
        inputTouchSetScrollJoystickZone(0.0f, 0.0f, 0.0f, 0.0f);
        inputTouchSetControlRects(nullptr, 0);
    }
    /* The five two-form panels go with the game as well. The hide below
       clears the pop-out half, but the in-window half is a plain flag that
       nothing here was resetting, and this path reaches overviewInWindowSet
       directly rather than through overviewInWindowChoose, which is where the
       mode switch clears them. Left set, a game played full screen with Send
       Message open came back to the NEXT game — classic mode by then — with
       the in-window panel drawn over the classic view and Players > Send
       Message reporting it closed, because in classic mode the menu reads the
       pop-out's flag. */
    s_showSysInfo      = false;
    s_showNetInfo      = false;
    s_showGameInfo     = false;
    s_showSendMsg      = false;
    s_showPlayersPanel = false;
    /* A tutorial message still up, or waiting to come back after another
       popup took its place (Leave Game from the pause menu opened over it),
       belongs to the game that is ending: drop it and lift its pause, or the
       next game would start paused under the old message. */
    tutorialOverlayReset();
    if (s_lastTutorialPause) {
        windowTutorialPause(nullptr, false);
        s_lastTutorialPause = false;
    }
    /* The Controller Disconnected box goes with the game as well, up or
       waiting to come back. Each host clears the lost-controller pause as
       the game ends, and the pause is only turned on when a controller
       disconnects, so a box left open would come up in the next game with a
       single player game running behind it. */
    controllerDisconnectClose();
    inputGamepadShutdown();
    /* All of these were made on the Map Overview pop-out's renderer. The
       renderer is kept for the next game (see popOutCreate), and each is made
       again on it the first time it is drawn. */
    overviewViewDestroy(s_overviewView);
    s_overviewView = nullptr;
    overviewSnapshotDestroy(s_overviewSnapshot);
    s_overviewSnapshot = nullptr;
    if (s_overviewTiles) {
        SDL_DestroyTexture(s_overviewTiles);
        s_overviewTiles = nullptr;
    }
    overviewDropSprites();
    s_overviewTilesRenderer = nullptr;
    s_overviewTilesScale    = 0;
    if (s_overviewCrosshair) {
        SDL_DestroyTexture(s_overviewCrosshair);
        s_overviewCrosshair = nullptr;
    }
    s_overviewCrosshairRenderer = nullptr;
    /* The pop-out's copies and its flag cache go with the game too. They
     * are freed here, while the renderer that made them is alive, and loaded
     * again on the same renderer when the next game draws them. */
    if (s_tilesPopOut) {
        SDL_DestroyTexture(s_tilesPopOut);
        s_tilesPopOut = nullptr;
    }
    s_tilesPopOutRenderer = nullptr;
    scnPanelViewsCleanup();
    destroyIconSlot(ICON_SLOT_POPOUT);
    flagsDestroy();
    /* Hidden, not destroyed. This runs at the end of every game, and the
     * main window goes on presenting afterwards (the lobby, the welcome
     * screen). Destroying a pop-out's Metal renderer here crashed the Steam
     * overlay on that next present — see popOutCreate. The windows and
     * renderers are destroyed at process exit, in sdl3ImguiDestroyPopOuts.
     * Nothing is raised: the player may be leaving for another program. */
    for (int i = 0; i < POPOUT_COUNT; i++) popOutHideEx(s_popOuts[i], false);
    destroyIconSlot(ICON_SLOT_MAIN);
    /* Renderer-free, so they outlive both slots and are freed once here. */
    if (s_iconBotChipSurfGreen) { SDL_DestroySurface(s_iconBotChipSurfGreen); s_iconBotChipSurfGreen = nullptr; }
    if (s_iconBotChipSurfRed) { SDL_DestroySurface(s_iconBotChipSurfRed); s_iconBotChipSurfRed = nullptr; }
    luaBrainFreeSettings(s_brainSettings);
    s_brainSettings      = nullptr;
    s_brainSettingsCount = 0;
#ifdef _WIN32
    if (s_snapPopup) { DestroyWindow(s_snapPopup); s_snapPopup = NULL; }
    if (s_snapFont) { DeleteObject(s_snapFont); s_snapFont = NULL; }
#endif
    /* Guard against the ImGui context already being destroyed.
     * The welcome dialog (imguiWelcomeShow) creates and tears down its own
     * ImGui context, so by the time we get here the context set up in
     * sdl3ImguiSetup may already be gone. */
    if (ImGui::GetCurrentContext() != nullptr) {
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }
    s_window   = nullptr;
    s_renderer = nullptr;
}

void sdl3ImguiDestroyPopOuts(void) {
    /* No test of s_window: sdl3ImguiCleanup has normally run already and
       cleared it, and the pop-outs it hid are still here. Their textures
       were freed there. */
    for (int i = 0; i < POPOUT_COUNT; i++) popOutDestroy(s_popOuts[i]);
}
