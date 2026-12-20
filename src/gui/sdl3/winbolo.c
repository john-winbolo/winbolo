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
*Name:          WinBolo
*Filename:      winbolo.c (SDL3)
*Author:        John Morrison
*Purpose:
*  SDL3 main event loop, timer callbacks, and all
*  functions declared in winbolo.h.  Replaces the
*  Win32 winbolo.c (WndProc + WM_COMMAND dispatch).
*
*  Menu commands from sdl3imgui.cpp call functions here
*  directly instead of posting Win32 messages.
*********************************************************/

/* MSVC: include crtdbg before SDL to avoid _malloca redefinition warning */
#ifdef _MSC_VER
#include <crtdbg.h>
#endif

/* SDL3 must come before bolo headers (#pragma pack assertions). */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <string.h>
#include <stdlib.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define chdir _chdir
#define getpid _getpid
#else
#include <unistd.h>
#endif

#include "../../common/wb_log.h"
#include "../../common/debug_switches.h"
#ifdef WINBOLO_CPU_SPEED_TEST
#include "cpu_speed_capacity.h"  /* cpuSpeedApplyStoredToBrains */
#endif
#include "../../winbolonet/winbolonet_core.h"
#include "native_dialog.h"
#include "bolo_rand.h"
#include "platform_net.h"
#include "client_render.h"
#include "client_frontend_tick.h"
#include "client_frontend_render.h"
#include "client_frontend_common.h"
#include "client_frontend_cpu.h"
#include "client_sim.h"
#include "frontend.h"
#include "../../steam/steam_wrapper.h"
#include "../../steam/steam_input_actions.h"
#include "client_net.h"
#include "server_sim.h"
#include "../../server/threads.h"
#include "../../server/server_lifecycle.h"  /* serverLifecycleGetBusyNs */
#include "gui_message.h"
#include "../brainsHandler.h"
#include "../clientmutex.h"
#include "../draw.h"
#include "../gamefront.h"
#include "../ui_mode.h"
#include "input.h"
#include "build_cursor.h"
#include "../lang.h"
#include "../sound.h"
#include "../voice.h"
#if defined(WB_VOICEDEBUG)
#include "voice_debug.h"
#endif
#include "../winbolo.h"
#include "sdl3draw.h"
#include "frame_limit.h"      /* the Frame rate setting; brings in frame_pacing.h */
#include "status_draw_hold.h" /* which status panel draws wait for the frame */
#include "sdl3imgui.h"
#include "dialogs/dialog_quit.h"
#include "../tiles.h"
#include "luabrainshandler.h"
#include "workshop_sync.h"
#include "../../scenario/scenario_host.h"
#include "bg_game.h"
#include "cursor.h"
#include "ping_overlay.h"   /* pingOverlayIsMenuOpen */

#include "dialog_backend.h"
#include "dialogs/imgui_messagebox.h"
#include "dialogs/imgui_tutorial_overlay.h"
#include "tutorial_text.h"
#include "../../common/sentry_integration.h"
#include "../../bothost/bothost_embed.h" /* botHostEmbedSetRecord */
#include "../../common/crash_handler.h"
#ifdef _WIN32
#include "../../logviewer/lv_utf8_path.h"
#endif

/* humanSim is owned by gamefront.c; declared up here so the timer
 * callback and main game-tick path can pass it to clientSim* wrappers. */
extern ClientSim *humanSim;

/* Forward declarations */
void sdl3MessageHandler(const char *message, const char *title);
static SDL_Rect getDefaultDisplayBounds(void);
static void windowEnsureOnScreen(SDL_Window *win);

/* -------------------------------------------------------
 * Globals declared by winbolo.h (extern in sdl3imgui.cpp)
 * ------------------------------------------------------- */

/* The choice of the Frame rate setting. Holds a FrameLimit (frame_pacing.h):
   Match display, 60, 30 or Unlimited. */
int frameRate = FRAME_LIMIT_DISPLAY;

/* Whether the Gunsight is shown or not */
bool showGunsight = FALSE;

/* Whether the sound effects are turned on or not */
bool soundEffects = TRUE;
/* Whether sound effects are panned by where they happen */
bool positionalSound = TRUE;
/* Do we play background sound */
bool backgroundSound = TRUE;

/* Sound effects volume (0-100), the MENU / Sound Volume preference; scales the
 * master volume for the mixer, and does not reach voice */
int soundVolume = 50;

/* Master volume (0-100), the MENU / Master Volume preference; scales the sound
 * effects and voice alike */
int windowMasterVolume = 100;

/* Is Sound Keepalive enabled */
bool useSoundKeepalive = TRUE;

/* Allow new players */
bool allowNewPlayers = TRUE;

/* 5 Message Shown Status */
bool showNewswireMessages = TRUE;
bool showAssistantMessages = TRUE;
bool showAIMessages = FALSE;
bool showNetworkStatusMessages = TRUE;
bool showNetworkDebugMessages = FALSE;

/* Automatic Scrolling */
bool autoScrollingEnabled = FALSE;

/* Smooth (pixel-level) scrolling for arrow keys.
   When TRUE, arrow keys scroll the map by sub-tile pixel
   amounts each tick.  When FALSE, the legacy 1-tile-at-a-time
   behavior (gated by INPUT_SCROLL_WAIT_TIME) is used. */
bool smoothScrollingEnabled = TRUE;

/* The Window scaling */
BYTE zoomFactor = ZOOM_FACTOR_NORMAL;

/* When TRUE, the letterbox/pillarbox bars shown in fullscreen (when the
   monitor aspect differs from the game) are filled gray instead of black. */
bool letterboxBarsGray = FALSE;

/* Whether Pillbox & base labels should be shown */
bool showPillLabels = FALSE;
bool showBaseLabels = FALSE;

/* Labels of stuff */
bool labelSelf = TRUE;
labelLen labelMsg = lblShort;
labelLen labelTank = lblShort;

/* SDL timer */
static SDL_TimerID timerGameID = 0;
/* This frame's main-thread game tick and drawing time, in performance
 * counter units, for the Bot Host's budget (botHostEmbedSetClientFrameMs). */
static Uint64 frameWorkCount = 0;

/* Key Settings */
keyItems keys;

/* Fix for breaking draw code with scrolling messages */
static bool drawBusy = FALSE;

/* Status panel draws asked for by the game tick are held until the frame is
   drawn, whether the tick ran at the top of the pass or inside the previous
   pass's frame wait. Each game loop frame repaints the whole window from
   the sim, status panels included (sdl3DrawMainScreen, or the download or
   returning-to-lobby screen), so a panel drawn earlier in the same pass
   round the loop is painted over before anyone sees it: each player
   arriving as a game starts asked for a full redraw of every panel that
   way. A pass round the loop that draws no frame (no tank yet, the round
   over) draws the panels once after it instead. The map overview draws its
   own way, so while it owns the window the draws go out as asked. The rules
   are in status_draw_hold.h. */
static StatusDrawHold statusHold;

/* Whether a status panel draw asked for now waits for the frame, noting that
   one is owed if so. */
static bool statusDrawHeld(void) {
  return statusDrawHoldAsk(&statusHold, sdl3DrawIsOverviewInWindow());
}

/* Are we in a menu or not */
bool isInMenu = FALSE;

/* Time to quit */
static bool winboloQuit = FALSE;
/* Raised only by windowSetQuitting — see windowIsQuitting below. */
static bool quitRequested = FALSE;
static bool finishedLoop = FALSE;

/* The background suspend and the solo-game freezes (the Steam overlay, the
 * controller-disconnected dialog, the pause menu, a tutorial message and the
 * native save-map dialog) are held in client_frontend_common.c and
 * client_frontend_pause.c, one body with iOS: clientFrontSuspend /
 * clientFrontSoloPause / clientFrontAnyPause.
 * This driver keeps only its own tick clock, which each release rebases. */

/* Tick counters */
static DWORD oldTick = 0;
static DWORD ttick = 0;
static DWORD oldFrameTick = 0;
static time_t ticks = 0;

/* Show alliance request flag */
static bool showAllianceReq = TRUE;

/* Flag set by the timer thread to request work on the main thread */
static SDL_AtomicInt needsGameTick = { 0 };

/* Forward declarations */
static Uint32 SDLCALL windowGameTimer(void *userdata, SDL_TimerID timerID, Uint32 interval);
static void windowRunGameTick(ClientSim *cs);
static void windowTickAndVoice(ClientSim *cs);
static bool windowFrameWaitSlice(void *ctx);
static void windowSteamOverlayActivated(ClientSim *cs, bool active);
static void windowSaveDialogPause(ClientSim *cs, bool active);
void windowTutorialPause(ClientSim *cs, bool active);
void windowControllerLostPause(ClientSim *cs, bool active);
void windowUserPause(ClientSim *cs, bool active);
void windowSettingsPause(ClientSim *cs, bool active);
#if defined(WINBOLO_SCENE3D)
/* The automatic 3D quality check (dialogs/imgui_autoq.h). */
bool imguiAutoQualityActive(void);
bool imguiAutoQualityGameShell(SDL_Window *window, SDL_Renderer *renderer);
#if defined(WINBOLO_FRAME_GRAPH)
#include "frame_graph.h"
/* The frame-time graph's clock in the game's loop: when the frame before
   ended, and how long this one has spent waiting so far (in present, and in
   the Frame rate setting's wait after it). A few clock reads and stores a
   frame, whether the graph is shown or not, so it has its history when it
   is turned on. s_graphSliceNs is the time the frame's wait spent on the
   game tick and the voice work between its slices (windowFrameWaitSlice),
   which is taken off the wait. */
static Uint64 s_graphFrameNs = 0;
static Uint64 s_graphWaitNs = 0;
static Uint64 s_graphSliceNs = 0;
#endif
#endif
static void windowSaveMapPoll(ClientSim *cs);
int winboloCC(void);

/* -------------------------------------------------------
 * Steam friend "Join Game" callback
 *
 * Fired during steam_run_callbacks() when a friend clicks
 * Join on our rich presence.  Parses the connect string
 * ("+connect host:port") and hands it to gamefront's URL
 * handler so the next gameFrontStart() picks it up.
 * ------------------------------------------------------- */
static void steamJoinRequested(const char *connect_str) {
  /* Expected format: "+connect host:port" */
  const char *prefix = "+connect ";
  if (strncmp(connect_str, prefix, strlen(prefix)) != 0) return;

  steam_set_achievement("ACH_STEAM_JOIN");
  steam_store_stats();

  char buf[FILENAME_MAX];
  snprintf(buf, sizeof(buf), "winbolo://%s", connect_str + strlen(prefix));
  gameFrontHandleUrlOpen(buf);

  /* Let the join dialog connect on its own once it opens, rather than
   * waiting for a manual Join click — this is a Steam-initiated join. */
  gameFrontRequestUdpAutoJoin();

  /* gameFrontHandleUrlOpen only stashes the target (address globals +
   * fileName + dlgState). Nothing acts on that stash on its own: the
   * welcome dialog runs its own modal loop and overwrites dlgState with its
   * own result on exit, and the in-game loop never reads it at all. So we
   * have to actively break whichever loop is currently running and steer it
   * to the UDP join dialog.
   *
   * This callback fires from steam_run_callbacks(), which is pumped both by
   * the welcome dialog's event loop and by the in-game loop. */
  if (gameFrontIsAtWelcome()) {
    /* Sitting in welcomeShow()'s modal loop: post a transition it consumes
     * at the top of each frame (same path as the macOS Dock menu), breaking
     * it out to the openInternetManual join dialog with the address
     * pre-filled. */
    gameFrontRequestTransition(openInternetManual);
  } else {
    /* A game/lobby loop is running: tear it down and return to the front
     * end (winboloQuit stays FALSE), where gameFrontStart picks up the
     * stashed winbolo:// target and opens the join dialog. Both flags are
     * reset at the top of each game loop, so setting them when neither the
     * welcome nor a game loop is active (e.g. a different front-end dialog)
     * is harmless. */
    finishedLoop = TRUE;
    winboloQuit = FALSE;
  }
}

#ifdef _WIN32
/* As <windows.h> has it; see lv_utf8_path.h for why it is written out. */
__declspec(dllimport) unsigned long __stdcall GetShortPathNameW(const wchar_t *lpszLongPath,
                                                                wchar_t *lpszShortPath,
                                                                unsigned long cchBuffer);

#define WINBOLO_CP_ACP 0u                    /* CP_ACP */
#define WINBOLO_NO_BEST_FIT 0x00000400ul     /* WC_NO_BEST_FIT_CHARS */

/* The -spmap path in a form the game's file code opens. SDL gives argv as
 * UTF-8, but the game opens the map (mapRead, the map's checksum, a
 * scenario beside it) with the C library's fopen, which reads a path in the
 * system's code page. The Log Viewer writes the map in the user's profile
 * folder, and that folder can have letters outside ASCII. So a path that is
 * not ASCII is changed to the code page form when every letter is in the
 * code page, else to the short (8.3) form of the path, which is ASCII when
 * the volume makes short names. Otherwise the path is given as it is. out
 * holds the result when it is not utf8 itself. */
static const char *winboloSpMapPath(const char *utf8, char *out, size_t outSize) {
  static wchar_t wide[LV_UTF8_PATH_WIDE_MAX];
  static wchar_t shortWide[LV_UTF8_PATH_WIDE_MAX];
  const char    *p;
  unsigned long  shortLen;
  int            usedDefault = 0;
  int            n;

  for (p = utf8; *p != '\0' && (unsigned char)*p < 0x80; p++) {
  }
  if (*p == '\0' || outSize == 0 || outSize > 0x7FFFFFFFu) {
    return utf8; /* ASCII is the same in every code page */
  }
  if (!lvUtf8ToWide(utf8, wide, LV_UTF8_PATH_WIDE_MAX)) {
    return utf8; /* not UTF-8: a code page path already */
  }
  n = WideCharToMultiByte(WINBOLO_CP_ACP, WINBOLO_NO_BEST_FIT, wide, -1, out, (int)outSize,
                          NULL, &usedDefault);
  if (n > 0 && !usedDefault) {
    return out;
  }
  shortLen = GetShortPathNameW(wide, shortWide, LV_UTF8_PATH_WIDE_MAX);
  if (shortLen > 0 && shortLen < LV_UTF8_PATH_WIDE_MAX) {
    usedDefault = 0;
    n = WideCharToMultiByte(WINBOLO_CP_ACP, WINBOLO_NO_BEST_FIT, shortWide, -1, out,
                            (int)outSize, NULL, &usedDefault);
    if (n > 0 && !usedDefault) {
      return out;
    }
  }
  return utf8;
}
#endif

/* -------------------------------------------------------
 * main — SDL3 entry point
 * ------------------------------------------------------- */
int main(int argc, char *argv[]) {
  const char *cmdLine = "";
  char connectArg[FILENAME_MAX];
  bool joinedViaSteam = FALSE;
  ClientSim *cs = NULL;
  bool spMapStart = FALSE;
#ifdef _WIN32
  static char spMapPath[FILENAME_MAX];
#endif
#if defined(WB_VOICEDEBUG)
  const char *voiceRecordDir = NULL;
  const char *voiceInjectPath = NULL;
#endif

  bolo_srand((uint64_t)time(NULL) ^ (uint64_t)getpid());

  /* Hold a process-wide Winsock reference for the app's lifetime. The
   * server-ping path (discoveryPingServer) does a WSAStartup/WSACleanup
   * pair per call, and runs concurrently from the game-browser's
   * fire-and-forget ping threads and the main thread's pre-flight host
   * ping. Without this baseline the refcount can hit zero when one ping
   * finishes while others have open sockets, and WSACleanup at zero
   * forcibly deallocates every socket in the process and cancels pending
   * blocking calls — corrupting the in-flight pings (observed as a
   * 0xc0000409 stack/heap fault on internet -> new -> back -> new). The
   * baseline keeps the count >= 1 so per-call pairs only ever go 2<->1.
   * Process exit reclaims it; no matching cleanup needed. */
  bolo_net_init();

  /* Every dialog runs its own event loop; this is what a quit seen in one of
   * them does.  Registered rather than called directly because the same
   * dialogs are linked into the standalone Log Viewer and Map Editor, which
   * have no main loop to end. */
  dialogSetQuitHandler(windowSetQuitting);

  /* Steam launches a "join game" / "connect to server" as a fresh process
   * with the rich-presence connect string on the command line:
   *     winbolo +connect host:port
   * which the OS tokenises into argv {"+connect", "host:port"}. The old loop
   * kept only the first non-empty token ("+connect") and dropped the address,
   * so a cold-launch join silently fell through to the main menu. Detect the
   * pair here and convert it to a winbolo:// URL — the form gameFrontStart
   * already routes to the UDP join dialog. Consume the address and keep
   * going rather than leaving the loop: the switches below are ordinary
   * command-line flags and have to be read whichever side of +connect they
   * are written on. */
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "+connect") == 0 && i + 1 < argc) {
      snprintf(connectArg, sizeof(connectArg), "winbolo://%s", argv[i + 1]);
      cmdLine = connectArg;
      joinedViaSteam = TRUE;
      i++;
      continue;
    }
    /* Brains run in the restricted Lua sandbox by default; this flag opens the
     * full standard library for users who trust the brain they're loading.
     * Captured per-brain at load time, so setting it here at startup suffices. */
    if (strcmp(argv[i], "--allow-unsafe-brains") == 0 ||
        strcmp(argv[i], "-allow-unsafe-brains") == 0) {
      luaBrainsSetAllowUnsafe(1);
      continue;
    }
    /* This computer's own Bot Host records the bots it runs (brain debug
     * files a server can fetch) only with this switch. Without it nothing
     * is recorded on this computer. */
    if (strcmp(argv[i], "-bothost-record") == 0 ||
        strcmp(argv[i], "--bothost-record") == 0) {
      botHostEmbedSetRecord(true);
      continue;
    }
    /* The same opt-out for the scenario scripts a game this client hosts
     * runs: the full Lua library and no memory or time limits, uploaded maps'
     * scripts included. One answer for the process, set here before any game
     * is hosted. */
    if (strcmp(argv[i], "--allow-unsafe-scripts") == 0 ||
        strcmp(argv[i], "-allow-unsafe-scripts") == 0) {
      scenarioHostSetUnsafeScripts(true);
      fprintf(stderr,
              "Note: --allow-unsafe-scripts — scenario scripts, including those "
              "in uploaded maps, now run with the full Lua library and no "
              "memory or time limits. Only run a server this way with content "
              "you trust.\n");
      continue;
    }
    /* "-spmap <file>": open single player on this map file, past the welcome
     * screen. The Log Viewer's "Open map at this time in single player"
     * starts the game this way. The file is the launch argument a bare map
     * name already is; the switch adds only the step past the welcome
     * screen, which is posted once the front end exists (below). */
    if (strcmp(argv[i], "-spmap") == 0 || strcmp(argv[i], "--spmap") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "-spmap needs a map file\n");
        continue;
      }
#ifdef _WIN32
      cmdLine = winboloSpMapPath(argv[i + 1], spMapPath, sizeof(spMapPath));
#else
      cmdLine = argv[i + 1];
#endif
      spMapStart = TRUE;
      i++;
      continue;
    }
    /* The voice capture-chain recorder. Both switches take a value, and both
     * consume it in every build: the clause below assigns anything left over
     * to cmdLine, which would read the value as a map name. */
    if (strcmp(argv[i], "--voice-record") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "--voice-record needs a directory\n");
        continue;
      }
#if defined(WB_VOICEDEBUG)
      voiceRecordDir = argv[i + 1];
#else
      fprintf(stderr,
              "--voice-record: this build does not carry the voice recorder\n");
#endif
      i++;
      continue;
    }
    if (strcmp(argv[i], "--voice-inject") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "--voice-inject needs a WAV file\n");
        continue;
      }
#if defined(WB_VOICEDEBUG)
      voiceInjectPath = argv[i + 1];
#else
      fprintf(stderr,
              "--voice-inject: this build does not carry the voice recorder\n");
#endif
      i++;
      continue;
    }
    if (cmdLine[0] == '\0') {
      cmdLine = argv[i];
    }
  }

  /* A check for machines with nobody at them: WINBOLO_DEBUG_AUTOSTART opens
   * single player the way -spmap does, and the lobby then starts the game
   * itself. Its value is a map file, or 1 for the map single player would
   * open on anyway. */
  {
    const char *autoStart = debugSwitchGet("WINBOLO_DEBUG_AUTOSTART");
    if (autoStart != NULL && autoStart[0] != '\0') {
      if (SDL_strcmp(autoStart, "1") != 0) {
        cmdLine = autoStart;
      }
      spMapStart = TRUE;
    }
  }

  sentryInit("WinBolo", argc, argv);

  /* Print a symbolized C stack trace on a fatal native exception. Installed
   * AFTER sentryInit so our filter chains to Sentry's — cloud report still
   * fires, and we also get an immediate local trace on stderr + a crash file. */
  crashHandlerInstall("WinBolo");

  dialogBackendInit();

#if !defined(_WIN32) && !defined(__APPLE__)
  /* Suppress "gtk_disable_setlocale() must be called before gtk_init()"
   * warning that SDL3's internal GTK init triggers. */
  {
    void *libgtk = SDL_LoadObject("libgtk-3.so.0");
    if (libgtk) {
      void (*disable_setlocale)(void) = (void (*)(void))SDL_LoadFunction(libgtk, "gtk_disable_setlocale");
      if (disable_setlocale) disable_setlocale();
      SDL_UnloadObject(libgtk);
    }
  }
#endif

  SDL_Init(0);

  wb_log_init("WinBolo", "WinBolo", "winbolo.log");
  atexit(wb_log_shutdown);

#ifdef WINBOLO_CPU_SPEED_TEST
  /* Before any brain loads: a CPU speed test result stored for this version
     gives Brain.capacity its speed_1t and speed_all. With none stored
     they stay 0, and the first game lobby runs the test (lobby_commands). */
  (void)cpuSpeedApplyStoredToBrains(WINBOLO_VERSION);
#endif

  if (!serverSimBotPoolInit(0)) {
    WB_CONSOLE_ERROR(WB_LOG_CAT_CLIENT, "serverSimBotPoolInit failed");
    return 1;
  }

  steam_init();
  steam_set_join_callback(steamJoinRequested);
  /* Mirror the in-game join callback: a cold-launch join via Steam also
   * unlocks the "joined via Steam" achievement. Deferred to here because
   * argv is parsed before the Steam API is up. */
  if (joinedViaSteam) {
    steam_set_achievement("ACH_STEAM_JOIN");
    steam_store_stats();
    /* Auto-connect once the pre-filled join dialog opens (see callback). */
    gameFrontRequestUdpAutoJoin();
  }
  /* Bring the Workshop directory up to date with what the player is
     subscribed to, so the first listing already offers it. Later changes
     arrive through workshopSyncPoll. */
  workshopSyncRun();
  /* Steam Input (Path A): start in Menu set — game launches into the
     main menu / lobby UI.  In-game switch handled per-frame in
     sdl3ImguiPumpAndRender.  No-op when running without the SDK. */
  steam_input_init();
  steam_input_activate_action_set(SI_SET_MENU);

  /* Set working directory to the executable's location so that relative
     paths like "data/svg/..." resolve correctly.  On macOS this is
     essential when launched as an app bundle (cwd defaults to /).
     iOS already does this in winbolo_ios.m. */
  {
    const char *basePath = SDL_GetBasePath();
    if (basePath) {
      chdir(basePath);
    }
  }


  if (clientMutexCreate() == FALSE) {
    imguiMessageBoxEx(DIALOG_BOX_TITLE, "Failed to create client mutex",
                      IMGUI_MSG_ERROR, IMGUI_MSG_OK);
    return 1;
  }

  /* Threads mutex must exist BEFORE gameFrontStart — the menu's
   * background bot game (bgGameCreate → serverSimCreateBot →
   * serverSimPublishControl → clientMutexWaitFor → threadsWaitForMutex)
   * runs during setup dialogs. Without this, SDL_LockMutex silently
   * no-ops on the NULL handle and the bg game's "lock" is fictional. */
  threadsCreate(FALSE);

  /* Voice runs for the life of the process. It comes up before
   * gameFrontStart because the pre-game dialogs the first start shows are
   * blocking loops that already expect it to exist; it brings up the audio
   * subsystem itself rather than relying on soundSetup's. A device that
   * will not open is not fatal — voiceInit leaves the module disabled and
   * every entry point no-ops. */
  voiceInit();

#if defined(WB_VOICEDEBUG)
  /* Injecting without recording writes nothing, so the file implies a
   * directory. The recorder is plain C stdio and does not make the
   * directory itself, so it is made here. */
  if (voiceInjectPath != NULL && voiceRecordDir == NULL) {
    voiceRecordDir = "./voice-rec";
  }
  if (voiceRecordDir != NULL) {
    if (!SDL_CreateDirectory(voiceRecordDir)) {
      WB_CONSOLE_WARN(WB_LOG_CAT_CLIENT,
                      "Voice recorder: cannot create %s: %s", voiceRecordDir,
                      SDL_GetError());
    }
    if (!voiceDebugStart(voiceRecordDir)) {
      WB_CONSOLE_WARN(WB_LOG_CAT_CLIENT,
                      "Voice recorder: recording did not start");
    }
  }
  if (voiceInjectPath != NULL && !voiceDebugInjectOpen(voiceInjectPath)) {
    WB_CONSOLE_WARN(WB_LOG_CAT_CLIENT,
                    "Voice recorder: injection did not start");
  }
#endif

  /* -spmap: the welcome screen takes a posted transition at the top of its
   * first frame, the way it takes one from the macOS Dock menu, and goes on
   * to single player as if that button was clicked. */
  if (spMapStart) {
    gameFrontRequestTransition(openSetup);
  }
  /* WINBOLO_DEBUG_SETTINGS3D, for machines with nobody at them: the same way
     to the Settings dialog, which then opens on its 3D tab. */
  if (debugSwitchGet("WINBOLO_DEBUG_SETTINGS3D") != NULL) {
    gameFrontRequestTransition(openSettings);
  }

  if (gameFrontStart(cmdLine, &keys, FALSE, &cs) == FALSE) {
    clientMutexDestroy();
    SDL_Quit();
    return 1;
  }
  /* The launch argument (winbolo:// join URL, map, or replay) is one-shot:
   * it drives only this first start. The restart calls below (lobby leave,
   * game end) must fall through to the normal welcome screen, so clear it —
   * otherwise a cold-launch join would re-route back into the join dialog
   * every time the player returns to the menu and try to reconnect to the
   * server they just left. */
  cmdLine = "";

  /* A message box opened during a game runs a loop of its own inside the game
   * loop, on the game's renderer. When the Frame rate setting has turned vsync
   * off, that loop has nothing to wait on and would use a whole CPU core, so
   * every dialog loop calls this wait after its present. Set once for the
   * life of the process: outside a game and while vsync is in force it makes
   * only the fallback wait (frame_fallback.h), which waits only when the
   * present did not. */
  sdl3ImguiSetDialogFrameWait(frameLimitDialogFrameEnd);

  /* The Log Viewer and the live spectator, when the game runs them, draw on
   * the game's renderer in loops of their own and call this wait after each
   * present, so they follow the Frame rate setting. Set once for the life of
   * the process: unless gamefront.c has entered the setting around a viewer
   * session, and while vsync is in force, it makes only the fallback wait.
   * Declared here by hand, as logviewer.h has it: that header cannot be
   * included in this file, because the viewer's headers and src/bolo's
   * define the same names. */
  {
    extern void (*logViewerFrameEndHook)(void);
    logViewerFrameEndHook = frameLimitViewerFrameEnd;
  }

  /* The server threads mutex outlives every per-session start/end cycle:
   * SDL's timer thread may still be running hostedServerTimerCb (which waits
   * on this mutex) while a session shuts down, and SDL_Quit only joins the
   * timer thread at the very end of main. Destroying the mutex before then
   * would strand that waiter on freed memory. */
  if (threadsCreate(FALSE) == FALSE) {
    clientMutexDestroy();
    SDL_Quit();
    return 1;
  }

  winboloQuit = FALSE;
  while (winboloQuit == FALSE) {
    /* Show lobby dialog if the server uses lobby mode */
    if (clientFrontInLobbyPhase(cs)) {
      const DialogBackend *db = dialogBackendGet();
      int lobbyResult = db->lobbyShow(cs);
      if (lobbyResult == 0) {
        /* The lobby closes the same way whether the player left the game or
         * quit the application, so ask which it was before the line below
         * overwrites the answer.  A quit skips the restart and tears the
         * session down for good. */
        if (windowIsQuitting()) {
          gameFrontEnd(&keys, FALSE, TRUE);
          break;
        }
        /* Player chose to leave — fall through to normal cleanup.
         * gamePlayed=FALSE because no tank exists during lobby. */
        winboloQuit = FALSE;  /* Signal that we want to return to menu */
        gameFrontEnd(&keys, FALSE, FALSE);
        if (gameFrontStart(cmdLine, &keys, TRUE, &cs) == FALSE) {
          winboloQuit = TRUE;
        }
        continue;
      }
      /* lobbyResult == 1: game started. Both MP and SP have already
       * had their world installed (MP via the UDP transport's
       * CTRL_GAME_PHASE LOBBY→RUNNING watcher; SP via the local
       * transport's localTick path), so the main loop just flips the
       * net status and falls into the per-frame game tick. */
      clientSimSetNetStatus(cs, netRunning);
      clientFrontTickReset();
      /* Set Steam rich presence now that the game is running */
      gameFrontUpdateSteamPresence(cs);
    }

    isInMenu = FALSE;
    finishedLoop = FALSE;
    windowReCreate();
    windowApplyMenuChecks(cs);

    /* Set up sound keepalive */
    if (soundEffects == TRUE) {
      soundKeepalive(useSoundKeepalive);
    }
    SDL_Delay(500);
    oldTick = SDL_GetTicks();
    oldFrameTick = oldTick;
    timerGameID = SDL_AddTimer(GAME_TICK_LENGTH, windowGameTimer, NULL);
    winboloQuit = TRUE;
    finishedLoop = FALSE;

    /* Enter the SDL3 main event loop */
    bool returnToLobby = FALSE;
    {
      bool done = FALSE;
      SDL_Window *sdlWin = sdl3DrawGetWindow();

      /* threadsCreate now runs earlier (right after clientMutexCreate)
       * so the menu's background bot game sees a real threads mutex. */

      /* Flush any stale SDL_QUIT events that may have been queued during
         dialog teardown. Without this, the main loop would exit immediately
         on its first sdl3ImguiProcessEvents() call. */
      SDL_FlushEvent(SDL_EVENT_QUIT);

      if (sdlWin) {
        /* All modes resizable - resizing auto-switches to Custom */
        SDL_SetWindowResizable(sdlWin, true);

        /* Get the monitor the window is about to occupy. The saved window
           position comes first, because that is where the window is placed
           below and its display may be a different shape from the one the
           dialog was on. Then the dialog/splash position, then the window's
           current display (it's the same SDL window from the dialog phase),
           then the primary display. */
        SDL_Rect usable;
        usable = getDefaultDisplayBounds();
        {
          SDL_DisplayID dispID = 0;
          int prefX, prefY;
          windowGetSavedPosition(&prefX, &prefY);
          if (prefX >= 0 && prefY >= 0) {
            SDL_Point savedPt = { prefX, prefY };
            dispID = SDL_GetDisplayForPoint(&savedPt);
          }
          if (!dispID) {
            SDL_Point dialogPt = { gameFrontDialogX, gameFrontDialogY };
            if (dialogPt.x >= 0 && dialogPt.y >= 0) {
              dispID = SDL_GetDisplayForPoint(&dialogPt);
            }
          }
          if (!dispID) {
            /* No saved or dialog position — use the window's current display */
            dispID = SDL_GetDisplayForWindow(sdlWin);
          }
          if (dispID) {
            SDL_GetDisplayUsableBounds(dispID, &usable);
          }
        }

        /* Determine target size, falling back to smaller cardinal if needed */
        int targetW, targetH;
        if (zoomFactor == ZOOM_FACTOR_CUSTOM) {
          windowGetCustomSize(&targetW, &targetH);
          if (targetW <= 0 || targetH <= 0) {
            targetW = 2 * SDL3_SCREEN_W;
            targetH = 2 * SDL3_SCREEN_H + MENU_BAR_HEIGHT;
          }
        } else {
          targetW = sdl3DrawGetZoomFactor() * SDL3_SCREEN_W;
          targetH = sdl3DrawGetZoomFactor() * SDL3_SCREEN_H + MENU_BAR_HEIGHT;
        }

        /* If target doesn't fit on this monitor, fall back to smaller cardinal sizes */
        if (targetW > usable.w || targetH > usable.h) {
          /* Try 4x, 3x, 2x, 1x until one fits */
          for (int z = 4; z >= 1; z--) {
            int cardW = z * SDL3_SCREEN_W;
            int cardH = z * SDL3_SCREEN_H + MENU_BAR_HEIGHT;
            if (cardW <= usable.w && cardH <= usable.h) {
              targetW = cardW;
              targetH = cardH;
              /* Update zoomFactor to match */
              zoomFactor = (BYTE)z;
              break;
            }
          }
        }

        /* Big Picture / Gamepad UI: leave the window maximised (set at
           creation) — don't size or reposition it from saved desktop prefs.
           Full screen mode is the same story: the window has been full screen
           since the menus and stays that way into the game, so sizing and
           positioning it from the windowed prefs would only fight that. */
        if (!steam_is_big_picture() && !gameFrontFullScreen) {
          SDL_SetWindowSize(sdlWin, targetW, targetH);

          /* Restore saved window position from preferences, but ensure it's on this monitor */
          {
            int savedX, savedY;
            windowGetSavedPosition(&savedX, &savedY);
            if (savedX >= 0 && savedY >= 0) {
              /* Clamp position to keep window on the target monitor */
              if (savedX + targetW > usable.x + usable.w) savedX = usable.x + usable.w - targetW;
              if (savedY + targetH > usable.y + usable.h) savedY = usable.y + usable.h - targetH;
              if (savedX < usable.x) savedX = usable.x;
              if (savedY < usable.y) savedY = usable.y;
              SDL_SetWindowPosition(sdlWin, savedX, savedY);
            } else {
              /* Center on the dialog's monitor */
              int centeredX = usable.x + (usable.w - targetW) / 2;
              int centeredY = usable.y + (usable.h - targetH) / 2;
              SDL_SetWindowPosition(sdlWin, centeredX, centeredY);
            }
          }
          /* Backstop for both branches: the clamp above works off the dialog's
             monitor and off the client area, so it can still leave the title
             bar off-screen once the window lands on another display. */
          windowEnsureOnScreen(sdlWin);
        }
        SDL_ShowWindow(sdlWin);
        SDL_RaiseWindow(sdlWin);
        /* The switch to full screen happened back in the dialog phase, where
           each dialog runs its own event loop, so the game's
           SDL_EVENT_WINDOW_RESIZED handler never saw it — and the sizing
           above is skipped, so nothing else triggers a rebuild either. That
           leaves the render target, tiles, fonts and status atlas sized for
           the old windowed surface. Rebuilding them against the live render
           output size fixes that, and is a no-op once the zoom matches. */
        if (gameFrontFullScreen) {
          sdl3DrawReconfigureZoom(0);
        }
      }
      guiMessageSetHandler(sdl3MessageHandler);

      /* Initialise ImGui here — after pre-game dialogs are done,
         so modal dialog event pumping can't corrupt ImGui frame state. */
      {
        SDL_Window *win = sdl3DrawGetWindow();
        SDL_Renderer *ren = sdl3DrawGetRenderer();
        if (win && ren) {
          sdl3ImguiSetup(win, ren);
        }
      }
      /* Clear any leftover ImGui nav focus so keyboard input
         reaches the game immediately (not captured by ImGui). */
      sdl3ImguiClearNavFocus();
      /* Every game view opens here, the first and each one after a return
         to the lobby, which keeps the ClientSim and so never reaches
         frontEndSetActiveClientSim. */
      sdl3ImguiNewGame(cs);
      /* The System Info panel's CPU rows start from this game view. */
      clientFrontCpuReset(cs, serverLifecycleGetBusyNs());
#if defined(WINBOLO_FRAME_GRAPH)
      /* And the frame-time graph: the lobby's frames are not the game's. */
      frameGraphClear(frameGraphGame());
      s_graphFrameNs = 0;
      s_graphWaitNs = 0;
#endif
      /* The Frame rate setting applies from here until the loop ends. */
      frameLimitEnter((FrameLimit)frameRate);

      while (done == FALSE) {
        /* Once a second, turn the time gathered into the CPU rows. Runs
           whether or not the game is paused, so the rows keep showing what
           this loop spends. */
        clientFrontCpuSample(serverLifecycleGetBusyNs());
#if defined(WINBOLO_SCENE3D)
        /* The automatic 3D quality check started in this game has the
           window to itself for its runs, about ten seconds in all, as the
           benchmark has the Settings dialog's. It is only started in a single
           player game, which the Settings panel's pause holds from the
           question asked before the check until the box saying what it came
           to is closed (imguiAutoQualityHoldsGame): the client and the hosted
           server stop, and the tick called here returns at once. */
        if (imguiAutoQualityActive()) {
          if (SDL_GetAtomicInt(&needsGameTick)) {
            SDL_SetAtomicInt(&needsGameTick, 0);
            windowRunGameTick(cs);
          }
          if (imguiAutoQualityGameShell(sdl3DrawGetWindow(),
                                        sdl3DrawGetRenderer())) {
#if defined(WINBOLO_FRAME_GRAPH)
            /* The check's frames are not the game's. */
            s_graphFrameNs = 0;
            s_graphWaitNs = 0;
#endif
            continue;
          }
        }
#endif
        sdl3ImguiProcessEvents(cs);
        steam_run_callbacks();
        workshopSyncPoll();
        /* A hosted game's bot capacity, for the lobby's Server max bots. */
        gameFrontPollHostedBotCapacity();
        /* Steam overlay open/close (updated by steam_run_callbacks above):
           pause a single-player game — freezing both the client and the
           server tick — and rebase the wallclock on close so the catch-up
           loop doesn't fast-forward the overlay duration.  Multiplayer is a
           no-op; a networked session must keep running with the overlay up. */
        {
          static bool s_lastOverlay = false;
          bool nowOverlay = steam_overlay_is_active();
          if (nowOverlay != s_lastOverlay) {
            windowSteamOverlayActivated(cs, nowOverlay);
            s_lastOverlay = nowOverlay;
          }
        }
        steam_input_run_frame();

        /* Keep in-game rich presence fresh — live player count, and the
         * host's external connect address once the tracker resolves it.
         * Throttled internally; gated to the running game so lobby/countdown
         * frames don't stomp the lobby presence. */
        if (cs && clientSimGetNetStatus(cs) == netRunning) {
          gameFrontTickSteamPresenceGame(cs);
        }

        /* Status panel draws wait for the frame from here on (see
           statusHold). On every pass but the first the hold is already
           open, from before the previous pass's frame wait. */
        statusDrawHoldBegin(&statusHold);

        /* The game tick, when the timer has asked for one, and the voice
           work. The frame wait at the end of the pass runs the same call
           between its slices. Neither runs once the loop has been told to
           finish, which the events above can do (a quit, or a network game
           found lost when the app comes back to the foreground). */
        if (finishedLoop == FALSE) {
          windowTickAndVoice(cs);
        }

        /* This computer's Bot Host: started on the server's ticket. */
        gameFrontBotHostService(cs);

        /* Detect game-over returning to lobby */
        if (clientFrontInLobbyPhase(cs)) {
          returnToLobby = TRUE;
          done = TRUE;
          /* The render below is skipped, so a tutorial message or scenario
           * popup still up here would never be closed by the render path's
           * round-end check: close it and lift its solo pause now, or it
           * waits frozen under the lobby with the game paused. */
          if (tutorialOverlayIsOpen()) {
            tutorialOverlayClose();
            windowTutorialPause(cs, false);
          }
          /* Skip this iteration's render: inLobby is already true, so
           * sdl3ImguiPumpAndRender's in-game-lobby seam (there for the
           * WASM client) would flash one lobby frame in the in-game
           * context and seed the lobby frame state that the blocking
           * imguiLobbyShow re-inits. The lobby dialog we're about to
           * re-enter owns all rendering from here. */
          continue;
        }

        /* The game window is minimised and no pop-out window can be seen:
           nothing is drawn on this pass. Skipped are the frame draw, the
           status panel redraw, the ImGui frame (the pop-outs are drawn
           inside it, which is why a visible pop-out keeps the loop drawing)
           and the present. Still run are everything above this point
           (events, so the event that restores the window is seen, the Steam
           callbacks, the tick and the voice work), the preferences' write,
           the Steam Input action set, the Mac menu bar, the two polls, and
           the tick and the voice work again inside the wait.
           The wait is 10 ms in every Frame rate choice, so the loop uses
           almost no CPU while hidden; without it a present on a minimised
           window can return at once and the loop would use a whole core.
           The status draw hold opened above stays open: panel draws asked
           for while hidden stay pending until the first frame drawn after
           the window is shown again, which repaints the panels or has them
           redrawn once. No graphics time is counted for this pass. */
        if (frameLimitMainWindowMinimised() && !sdl3ImguiAnyPopoutVisible()) {
          sdl3ImguiPumpNoDraw(cs);
          clientFrontPollScenarioPlayer();
          windowSaveMapPoll(cs);
          (void)frameLimitHiddenWait(windowFrameWaitSlice, cs);
#if defined(WINBOLO_FRAME_GRAPH)
          /* No frame was drawn: the frame-time graph starts again from the
             first frame drawn after the window is shown. */
          s_graphFrameNs = 0;
          s_graphWaitNs = 0;
#endif
          if (finishedLoop) {
            done = TRUE;
          }
          continue;
        }

        /* The frame is redrawn on every pass round the loop. How long a
           pass takes is decided by frame_limit.c from the Frame rate
           setting: vsync, a wait after the present, or neither. With
           double buffering, a pass that skipped the redraw would show
           stale content from the alternate backbuffer, a visible
           "jump-back" flicker. */
        {
          DWORD tick = SDL_GetTicks();
          Uint64 drawStart = SDL_GetPerformanceCounter();
          clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
          clientMutexWaitFor();
          /* The 3D view's world stands still while the game is paused: any
             of the player's own pauses (the pause key, the pad's menu,
             Settings in a single player game, a tutorial message, a lost
             controller, the save dialog, the Steam overlay, the window in
             the background), or the server's pause of a network game,
             which a player's pause of one is too. The server pausing only
             its AI players leaves the world moving. */
          sdl3DrawSetScene3dPaused(
              clientFrontAnyPause() ||
              (cs != NULL && clientSimIsRunning(cs) &&
               (clientSimGetServerPauseFlags(cs) & SIM_PAUSE_FLAG_GAME) != 0));
          if (finishedLoop == FALSE) {
#if defined(WINBOLO_SCENE3D)
            if (sdl3ImguiView3dAboutToOpen(cs)) {
              /* A game that opens in the 3D view: its first picture is
                 black, not the classic view's. */
              SDL_Renderer *ren = sdl3DrawGetRenderer();
              if (ren) {
                SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
                SDL_RenderClear(ren);
              }
            } else
#endif
            {
              clientFrontRenderPrepare(cs, tick);
              clientRenderFrame(cs, redraw);
            }
          }
          clientMutexRelease();
          /* The panels the frame did not repaint are drawn now, once. If
             the game is not running or is in the lobby, frontEndRedrawAll
             returns and the panels wait for the next frame. */
          if (statusDrawHoldEnd(&statusHold)) frontEndRedrawAll(cs);
          /* The in-window map overview draws from the snapshot the frame
             above filled, now that the lock is off. */
          sdl3DrawFlushOverviewInWindow();
          /* Render the ImGui overlay: the interface is drawing too. The
             present below is left out of the Bot Host's frame time: with
             vsync it waits, and a wait is not work. */
          sdl3ImguiPumpAndRender(cs);
          clientFrontCpuEnd();
          frameWorkCount += SDL_GetPerformanceCounter() - drawStart;
          botHostEmbedSetClientFrameMs(
              (double)frameWorkCount * 1000.0 /
              (double)SDL_GetPerformanceFrequency());
          frameWorkCount = 0;
        }

        /* Present the frame. It is timed as the wait on the graphics card
           (clientFrontCpuPresent). */
        {
          SDL_Renderer *ren = sdl3DrawGetRenderer();
          sdl3DrawDebugFrameDump();
          sdl3ImguiDebugShots(cs);
#if defined(WINBOLO_FRAME_GRAPH)
          Uint64 presentNs = SDL_GetTicksNS();
          clientFrontCpuPresent(ren);
          s_graphWaitNs += SDL_GetTicksNS() - presentNs;
#else
          clientFrontCpuPresent(ren);
#endif
        }
        clientFrontPollScenarioPlayer();  /* tutorial finished; language, input */
        /* Pick up a native save-map dialog the player has answered. The
           dialog is asynchronous precisely so this loop — which is what
           pumps the client transport — keeps running while it is open. */
        windowSaveMapPoll(cs);

        /* Status panel draws made by a tick inside the wait below wait for
           the next frame, like the ones made by a tick at the top of the
           loop. The hold stays open until that frame is drawn; opening it
           again at the top of the next pass changes nothing. */
        statusDrawHoldBegin(&statusHold);

        /* The one wait of the frame. When the Frame rate setting paces with
           its own wait (60 or 30 on a faster display) the wait is made
           here; otherwise vsync did the waiting inside the present above,
           or the choice is Unlimited and nothing waits.
           A wait longer than 5 ms is made in slices, and the game tick and
           the voice work run between the slices. At 30 a frame lasts 33 ms,
           which is three 10 ms steps of the client; run once per pass, the
           three would run and be sent together, and the tank would move in
           jumps.
           The wait ends early when a tick finishes the loop or finds the
           game back in the lobby. The return value is not needed: the next
           statement tests finishedLoop, and the lobby test at the top of
           the loop runs before anything is drawn. */
#if defined(WINBOLO_FRAME_GRAPH)
        {
          /* The frame-time graph counts the wait as waiting, less the tick
             and voice work run between its slices, which is the game's work
             and not waiting. */
          Uint64 waitNs = SDL_GetTicksNS();
          s_graphSliceNs = 0;
          (void)frameLimitFrameEnd(windowFrameWaitSlice, cs);
          Uint64 spentNs = SDL_GetTicksNS() - waitNs;
          s_graphWaitNs +=
              spentNs > s_graphSliceNs ? spentNs - s_graphSliceNs : 0;
        }
#else
        (void)frameLimitFrameEnd(windowFrameWaitSlice, cs);
#endif
#if defined(WINBOLO_FRAME_GRAPH)
        /* The frame ends here for the graph: from the last frame's end to
           this one's, and the part of it spent waiting. */
        {
          Uint64 endNs = SDL_GetTicksNS();
          if (s_graphFrameNs != 0) {
            frameGraphAdd(frameGraphGame(),
                          (float)(endNs - s_graphFrameNs) / 1.0e6f,
                          (float)s_graphWaitNs / 1.0e6f);
          }
          s_graphFrameNs = endNs;
          s_graphWaitNs = 0;
        }
#endif

        /* While the 3D view is prepared, each frame's length and the game
           ticks it ran, as a debug line: the 2D game stays playable through
           it, and this is how that is checked. */
        {
          static Uint64 prepFrameNs = 0;
          static time_t prepTicks = 0;
          Uint64 nowNs = SDL_GetTicksNS();
          if (sdl3DrawScene3dPreparing()) {
            if (prepFrameNs != 0) {
              SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                           "3D view: a frame while the view is prepared: "
                           "%.1f ms, %d game ticks",
                           (double)(nowNs - prepFrameNs) / 1.0e6,
                           (int)(ticks - prepTicks));
            }
            prepFrameNs = nowNs;
            prepTicks = ticks;
          } else {
            prepFrameNs = 0;
          }
        }

        if (finishedLoop) {
          done = TRUE;
        }
      }
      /* The menus and the lobby run with vsync on, whatever the Frame rate
         setting. Every way out of the loop comes through here. */
      frameLimitLeave();
      /* The loop is always left with the hold open (it is opened before the
         frame wait and at the top of a pass): nothing is held outside the
         loop. */
      statusDrawHoldReset(&statusHold);
      /* The rows stop reading this ClientSim, which may go from here. */
      clientFrontCpuReset(NULL, serverLifecycleGetBusyNs());

      if (sdlWin) {
        SDL_SetWindowResizable(sdlWin, true);
        SDL_HideWindow(sdlWin);
      }
    }

    finishedLoop = TRUE;

    /* The player's own pause, the Settings pause or the lost-controller
       pause left on would stop the next game's ticks. */
    windowControllerLostPause(NULL, false);
    windowUserPause(NULL, false);
    windowSettingsPause(NULL, false);

    /* Release the remote talkers with the game they belong to — player
     * numbers are handed out afresh next time, so a stale decoder would be
     * fed someone else's voice. */
    voiceReset();

    /* Kill Timer */
    SDL_RemoveTimer(timerGameID);
    timerGameID = 0;

    /* If returning to lobby after game-over, skip full teardown
     * and loop back to show the lobby dialog again.  Not if the player quit:
     * the round can drain to the lobby in the same frame the quit arrives,
     * and the line below would answer winboloQuit for them. */
    if (returnToLobby && !windowIsQuitting()) {
      gameFrontSaveTankPrefs(cs);
      sdl3ImguiCleanup();
      winboloQuit = FALSE;
      continue;
    }

    sdl3ImguiCleanup();
    gameFrontEnd(&keys, TRUE, winboloQuit);

    if (winboloQuit == FALSE) {
      if (gameFrontStart(cmdLine, &keys, TRUE, &cs) == FALSE) {
        winboloQuit = TRUE;
      }
    }
  }

  /* Stop the hosted-server tick timer BEFORE we tear down the
   * mutex it grabs — otherwise SDL_Quit waits for the timer thread,
   * the timer fires hostedServerTimerCb one last time, and
   * threadsReleaseMutex hits "mutex not owned by this thread"
   * because clientMutexDestroy already nuked the mutex. */
  gameFrontShutdownServer();

  clientMutexDestroy();
  /* Explicit cleanup before SDL_Quit so leak checks see freed memory */
  sdl3ImguiCleanup();
  /* Stop and join the SDL audio mixer thread before the teardown below frees
   * the bots/Lua brains. The mixer feeds the converter continuously (silence
   * too), so leaving it live races bgGameDestroy's frees and can crash the
   * audio thread mid-conversion. */
  soundCleanup();
  voiceCleanup();
  /* Tear down the process-lifetime welcome-screen bg before the renderer
   * and the bot pool: bgGameDestroy calls SDL_DestroyTexture on
   * bg->tilesTex (renderer must still be alive — SDL3 docs say destroying
   * a renderer invalidates its child textures, so destroying a texture
   * afterwards is UB), and bg destruction publishes control events through
   * its sim's subscribers (worker pool must still be live for that flush). */
  {
    BgGame *bg = bgGameGetShared();
    if (bg != NULL) {
      bgGameSetShared(NULL);
      bgGameDestroy(bg);
      SDL_free(bg);
    }
  }
  sdl3DrawCleanup();
  /* Tear down Steam Input before the parent Steam API — Shutdown
     calls into ISteamInput which requires the SteamAPI to be alive. */
  steam_input_shutdown();
  steam_shutdown();
  serverSimBotPoolDestroy();
#ifdef WINBOLO_CPU_SPEED_TEST
  /* A lobby's CPU speed test is stopped when the lobby closes, but its
     threads finish the step they are on. Let them end before SDL goes. */
  cpuSpeedBackgroundCancel();
  (void)cpuSpeedBackgroundWait(2000);
#endif
  SDL_Quit();
  threadsDestroy();
  sentryClose();
  return 0;
}

/* -------------------------------------------------------
 * SDL message handler for guiMessageSetHandler
 * ------------------------------------------------------- */
void sdl3MessageHandler(const char *message, const char *title) {
  imguiMessageBoxEx(title ? title : "WinBolo",
                    message ? message : "",
                    IMGUI_MSG_INFO, IMGUI_MSG_OK);
}

/* -------------------------------------------------------
 * windowGameTimer — SDL3 timer callback (runs on timer thread)
 * Just signals the main thread; all game logic runs there.
 * ------------------------------------------------------- */
static Uint32 SDLCALL windowGameTimer(void *userdata, SDL_TimerID timerID, Uint32 interval) {
  (void)userdata;
  (void)timerID;

  if (clientSimHasTransport(humanSim)) {
    SDL_SetAtomicInt(&needsGameTick, 1);
  }
  return interval;
}

/* -------------------------------------------------------
 * windowRunGameTick — game logic, called from main thread only
 * ------------------------------------------------------- */
static void windowRunGameTick(ClientSim *cs) {
  static bool inBrain = FALSE;
  static BYTE t2 = 0;
  bool used = FALSE;
  bool brainRunning;

  /* App is backgrounded (Deck home button / sleep), the Steam overlay is
     open, the controller-disconnected dialog is up, the controller pause
     menu is open, or the native save-map picker is up in a solo game — skip
     all tick work.  The matching resume (windowResumeForeground /
     windowSteamOverlayActivated / windowControllerLostPause /
     windowDeckPause / windowSaveDialogPause) resets the wallclock baseline
     so we don't fast-forward the paused interval. */
  if (clientFrontAnyPause())
    return;

  brainRunning = brainHandlerIsBrainRunning();

  /* Check if the UDP server has disconnected or timed out.
   * Only check for UDP transports (serverSim == NULL means not local). */
  if (clientSimHasTransport(cs) && gameFrontGetServerSim() == NULL &&
      clientSimGetConnectState(cs) == CLIENT_CONNECT_SERVER_SHUTDOWN) {
    /* A localized reason is set when the client itself gave up (e.g. an
     * unrecoverable map desync); a plain server shutdown leaves it NULL and
     * falls back to the generic lost-connection message. */
    const char *reason = clientSimGetConnectErrorReason(cs);
    clientSimConnectionLost(cs);
    imguiMessageBoxEx(DIALOG_BOX_TITLE,
                      reason ? reason
                             : "You have lost your connection to the server.\n"
                               "Returning to menu.",
                      IMGUI_MSG_ERROR, IMGUI_MSG_OK);
    finishedLoop = TRUE;
    /* The message box above runs a loop of its own, so the player can quit
     * from it.  Returning to the menu is only the answer if they didn't. */
    if (!quitRequested) winboloQuit = FALSE;
    return;
  }

  ttick = SDL_GetTicks();
  Uint64 workStart = SDL_GetPerformanceCounter();
  clientFrontCpuBegin(CLIENT_FRONT_CPU_SIM);
  /* Update the game objects if required */
  if ((ttick - oldTick) > GAME_TICK_LENGTH) {
    while ((ttick - oldTick) > GAME_TICK_LENGTH) {
      /* One keys/game/lobby half-step lives in the shared client-frontend tick
       * core (both desktop and web call it); the brain and per-second stat
       * rollover below stay here in the driver. Bot brains tick on the server
       * timer thread, so a game step needs no main-thread brain accounting. */
      if (clientFrontRunTickStep(cs)) {
        t2++;
        ticks++;
        used = TRUE;
      }
      oldTick += GAME_TICK_LENGTH;
      if (oldTick > ttick) {
        oldTick = ttick;
      }
    }
  }
  clientFrontCpuEnd();
  frameWorkCount += SDL_GetPerformanceCounter() - workStart;

  /* AI */
  if (used == TRUE && inBrain == FALSE && brainRunning == TRUE && clientSimGetNetStatus(cs) != netFailed) {
    clientMutexWaitFor();
    inBrain = TRUE;
    clientMutexRelease();
    clientFrontCpuBegin(CLIENT_FRONT_CPU_AI);
    brainHandlerRun();
    clientFrontCpuEnd();
    clientMutexWaitFor();
    inBrain = FALSE;
    clientMutexRelease();
  }

  if (t2 >= 19) {
    netSecond();
    t2 = 0;
    winboloCC();
  }

}

/* -------------------------------------------------------
 * windowTickAndVoice — the sim work of one pass round the game
 * loop. Main thread only. Called at the top of each pass and
 * between the slices of the frame wait.
 * ------------------------------------------------------- */
static void windowTickAndVoice(ClientSim *cs) {
  /* Run game tick on main thread when timer signals */
  if (SDL_GetAtomicInt(&needsGameTick)) {
    SDL_SetAtomicInt(&needsGameTick, 0);
    windowRunGameTick(cs);
  }

  /* Voice encode/decode runs here, on the main thread, beside the
   * game tick — the codec state has no lock of its own. */
  voiceTick(cs);
}

/* -------------------------------------------------------
 * windowFrameWaitSlice — called by frameLimitFrameEnd and
 * frameLimitHiddenWait between the slices of their wait (a
 * FrameLimitSliceFn); ctx is the ClientSim. Runs the tick
 * and the voice work, and ends the wait when the loop is
 * finishing or the game has gone back to the lobby. When
 * the loop is already finishing it ends the wait without
 * running either: the tick that found the server gone has
 * shown its message, the connection still reads as lost,
 * and another tick would show the message again.
 * ------------------------------------------------------- */
static bool windowFrameWaitSlice(void *ctx) {
  ClientSim *cs = (ClientSim *)ctx;

  if (finishedLoop) {
    return true;
  }
#if defined(WINBOLO_FRAME_GRAPH)
  {
    Uint64 startNs = SDL_GetTicksNS();
    windowTickAndVoice(cs);
    s_graphSliceNs += SDL_GetTicksNS() - startNs;
  }
#else
  windowTickAndVoice(cs);
#endif
  return finishedLoop || clientFrontInLobbyPhase(cs);
}

/* -------------------------------------------------------
 * windowWnd — legacy compat (returns NULL on SDL3)
 * ------------------------------------------------------- */
void *windowWnd(void) {
  return NULL;
}

/* -------------------------------------------------------
 * windowSetQuitting — signal the main loop to exit
 * ------------------------------------------------------- */
void windowSetQuitting(void) {
  quitRequested = TRUE;
  winboloQuit = TRUE;
  finishedLoop = TRUE;
}

/* -------------------------------------------------------
 * windowIsQuitting — did the player ask to quit?
 *
 * Not the same question as winboloQuit, which the game loop
 * sets TRUE on the way in as its default answer: a loop that
 * ends with nobody saying otherwise ends the application.
 * quitRequested is only ever raised by windowSetQuitting, so
 * it still means what it says while a game is running.
 * ------------------------------------------------------- */
bool windowIsQuitting(void) {
  return quitRequested;
}

/* -------------------------------------------------------
 * Suspend / resume — Steam Deck Verified requirement.
 * Driven by SDL_EVENT_WILL_ENTER_BACKGROUND (sleep / home
 * button / overlay) and SDL_EVENT_DID_ENTER_FOREGROUND.
 * The suspend state is in client_frontend_pause.c; the
 * solo-session test and the hosted-server pause are in
 * client_frontend_common.c.
 * ------------------------------------------------------- */

void windowSuspendBackground(ClientSim *cs) {
  /* Pause local sim (windowRunGameTick early-outs on clientFrontAnyPause)
     and mute audio.  Network state is left as-is; UDP will time out on its
     own.  In single-player we also freeze the server tick so the world
     holds; a listen-server host keeps serving.  Idempotent — duplicate
     WILL_ENTER_BACKGROUND events from SDL are safe. */
  clientFrontSuspend(cs);
}

void windowResumeForeground(ClientSim *cs) {
  if (!clientFrontResumeBegin()) return;

  if (cs != NULL && clientSimGetNetType(cs) == netUdp) {
    /* Network game: UDP timeout has almost certainly killed the
       session and the server has moved on.  Disconnect cleanly via
       the same flow as the in-tick connection-lost handler — show the
       standard "you have been disconnected" message and drop back to
       menu via finishedLoop=TRUE.  No reconnect, no state freeze. */
    clientSimConnectionLost(cs);
    imguiMessageBoxEx(DIALOG_BOX_TITLE,
                      "You have lost your connection to the server.\n"
                      "Returning to menu.",
                      IMGUI_MSG_ERROR, IMGUI_MSG_OK);
    finishedLoop = TRUE;
    if (!quitRequested) winboloQuit = FALSE;
  } else {
    /* Single-player / tutorial / main menu: reset the catchup-loop
       wallclock baseline so the while ((ttick - oldTick) > GAME_TICK_LENGTH)
       loop in windowRunGameTick doesn't try to simulate every frame
       of the suspend duration in one go. */
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
  clientFrontResumeEnd(cs);
}

/* Steam in-game overlay opened/closed.  Solo sessions only (single-player or
   tutorial): freeze the client and server sim while the overlay is up and
   rebase the catch-up wallclock on close so we don't simulate the overlay
   duration in one burst.  Multiplayer is a no-op — a networked game keeps
   running with the overlay open. */
static void windowSteamOverlayActivated(ClientSim *cs, bool active) {
  if (clientFrontSoloPause(cs, CLIENT_FRONT_PAUSE_OVERLAY, active)) {
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
}

/* Controller-disconnected dialog opened/closed.  Solo sessions only (single-
   player or tutorial): freeze the client and server sim while the dialog is up
   and rebase the catch-up wallclock on close, mirroring
   windowSteamOverlayActivated.  Multiplayer is a no-op — the dialog still
   shows but the networked game keeps running. */
void windowControllerLostPause(ClientSim *cs, bool active) {
  if (clientFrontSoloPause(cs, CLIENT_FRONT_PAUSE_CONTROLLER_LOST, active)) {
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
}

/* Controller pause menu opened/closed (Start button / Escape).  Solo sessions
   only (single-player or tutorial): freeze the client and server sim while the
   menu is up and rebase the catch-up wallclock on close, mirroring
   windowControllerLostPause.  Multiplayer is a no-op — the menu still shows but
   the networked game keeps running, so the player isn't booted for idling. */
void windowDeckPause(ClientSim *cs, bool active) {
  if (clientFrontSoloPause(cs, CLIENT_FRONT_PAUSE_DECK, active)) {
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
}

/* Tutorial message overlay opened/closed. Only in a shipped tutorial, which is
   always single-player (clientFrontPopupPausesGame); a scenario popup in any
   other game leaves it running: freeze the client and server sim while a
   message is up and rebase the catch-up wallclock on close, mirroring
   windowDeckPause. Driven by the overlay's open/close edge in the render path.
   Rebasing on close is what keeps a held turn or dismissing fire press from
   carrying into the game: the next game tick is one tick out, by which point a
   tapped button has lifted and the input gate has already swallowed everything
   while the message was up. */
void windowTutorialPause(ClientSim *cs, bool active) {
  if (clientFrontSoloPause(cs, CLIENT_FRONT_PAUSE_TUTORIAL, active)) {
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
}

/* Native save-map dialog opened/closed.  Solo sessions only (single-player or
   tutorial): freeze the client and server sim while the picker is up and
   rebase the catch-up wallclock on close, mirroring windowTutorialPause.
   Multiplayer is a no-op — a networked game must keep running underneath the
   picker, which is exactly what the poll below makes possible. */
static void windowSaveDialogPause(ClientSim *cs, bool active) {
  if (clientFrontSoloPause(cs, CLIENT_FRONT_PAUSE_SAVE_DIALOG, active)) {
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
}

/* The player's own pause of a single player game turned on or off.  Solo
   sessions only (single-player or tutorial): freeze the client and server sim
   while it is on and rebase the catch-up wallclock when it is turned off, so
   the time paused is not run in one burst on the resume, as
   windowDeckPause does.  Multiplayer is a no-op. */
void windowUserPause(ClientSim *cs, bool active) {
  if (clientFrontSoloPause(cs, CLIENT_FRONT_PAUSE_USER, active)) {
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
}

/* The in-game Settings panel opened or closed in a single player game.  Solo
   sessions only: freeze the client and server sim while the panel is open
   and rebase the catch-up wallclock when it closes, as windowUserPause does.
   A reason of its own, so closing Settings does not end the player's own
   pause.  Multiplayer is a no-op. */
void windowSettingsPause(ClientSim *cs, bool active) {
  if (clientFrontSoloPause(cs, CLIENT_FRONT_PAUSE_SETTINGS, active)) {
    oldTick = SDL_GetTicks();
    ttick = oldTick;
  }
}

/* -------------------------------------------------------
 * windowReCreate — prepare for game run
 * ------------------------------------------------------- */
void windowReCreate(void) {
  /* SDL3 draw is already set up by gameFrontStart.
   * Reset the window title back to the default after dialogs. */
  SDL_Window *win = sdl3DrawGetWindow();
  if (win) {
    SDL_SetWindowTitle(win, WIND_TITLE);
  }
}

/* -------------------------------------------------------
 * windowApplyMenuChecks — apply prefs to backend
 * ------------------------------------------------------- */
void windowApplyMenuChecks(ClientSim *cs) {
  clientSimSetGunsight(cs, showGunsight);
  clientSimSetAutoScroll(cs, autoScrollingEnabled);
  clientSimSetLabelOwnTank(cs, labelSelf);
  clientSimSetLabelMessage(cs, labelMsg);
  clientSimSetLabelTankLabel(cs, labelTank);
  clientSimShowMessages(cs, MSG_NEWSWIRE, showNewswireMessages);
  clientSimShowMessages(cs, MSG_ASSISTANT, showAssistantMessages);
  clientSimShowMessages(cs, MSG_AI, showAIMessages);
  clientSimShowMessages(cs, MSG_NETSTATUS, showNetworkStatusMessages);
  clientSimShowMessages(cs, MSG_NETWORK, showNetworkDebugMessages);
}

/* -------------------------------------------------------
 * Key get/set (used by Key Setup modal in sdl3imgui.cpp)
 * ------------------------------------------------------- */
void windowGetKeys(keyItems *value) {
  *value = keys;
}

void windowSetKeys(keyItems *value) {
  keys = *value;
}

/* -------------------------------------------------------
 * Zoom factor
 * ------------------------------------------------------- */
void windowSetZoomFactor(BYTE amount) {
  zoomFactor = amount;
}

BYTE windowGetZoomFactor(void) {
  return zoomFactor;
}

/* Saved custom window position and size */
static int s_customWinX = SDL_WINDOWPOS_CENTERED;
static int s_customWinY = SDL_WINDOWPOS_CENTERED;
static int s_customWinW = 0;
static int s_customWinH = 0;

/* Window position (for all zoom modes) */
static int s_windowX = SDL_WINDOWPOS_CENTERED;
static int s_windowY = SDL_WINDOWPOS_CENTERED;

void windowGetSavedPosition(int *x, int *y) {
  *x = s_windowX;
  *y = s_windowY;
}

void windowSetSavedPosition(int x, int y) {
  s_windowX = x;
  s_windowY = y;
}

void windowGetCustomSize(int *w, int *h) {
  *w = s_customWinW;
  *h = s_customWinH;
}

void windowSetCustomSize(int w, int h) {
  s_customWinW = w;
  s_customWinH = h;
}

static SDL_Rect getDefaultDisplayBounds(void) {
    SDL_Rect bounds = {0, 0, 1920, 1080};
    SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    if (primary) SDL_GetDisplayUsableBounds(primary, &bounds);
    return bounds;
}

/* Nudge a window so its frame — title bar included — sits inside the usable
   area of the display it is actually on. SDL positions the client area, so a
   position that looks valid can still leave the caption above the screen with
   no way to drag the window back. Safe to call after any move or resize. */
static void windowEnsureOnScreen(SDL_Window *win) {
  if (!win) return;

  int x, y, w, h;
  SDL_GetWindowPosition(win, &x, &y);
  SDL_GetWindowSize(win, &w, &h);

  /* Bounds of the display the window is on now, not of the one a saved
     coordinate came from — that monitor may be a different shape, or gone. */
  SDL_Rect usable;
  SDL_DisplayID dispID = SDL_GetDisplayForWindow(win);
  if (!dispID || !SDL_GetDisplayUsableBounds(dispID, &usable)) {
    usable = getDefaultDisplayBounds();
  }

  /* The frame the window manager draws around the client area. Some backends
     can't report it; zero borders then clamp the client area alone. */
  int top = 0, left = 0, bottom = 0, right = 0;
  if (!SDL_GetWindowBordersSize(win, &top, &left, &bottom, &right)) {
    top = 0; left = 0; bottom = 0; right = 0;
  }

  int newX = x, newY = y;
  if (newX + w + right > usable.x + usable.w) newX = usable.x + usable.w - w - right;
  if (newY + h + bottom > usable.y + usable.h) newY = usable.y + usable.h - h - bottom;
  /* Floors applied last, so a window bigger than the display loses its right
     and bottom edges rather than its caption. */
  if (newX < usable.x + left) newX = usable.x + left;
  if (newY < usable.y + top) newY = usable.y + top;

  if (newX != x || newY != y) {
    SDL_SetWindowPosition(win, newX, newY);
  }
}

void windowComputeAspectCorrectSize(int actualW, int actualH, int actualX, int actualY,
                                     int *outW, int *outH, int *outX, int *outY) {
  int contentH = actualH - MENU_BAR_HEIGHT;
  int correctContentH = actualW * SDL3_SCREEN_H / SDL3_SCREEN_W;
  if (correctContentH <= contentH) {
    *outW = actualW;
    *outH = correctContentH + MENU_BAR_HEIGHT;
    *outX = actualX;
    *outY = actualY + (actualH - *outH) / 2;
  } else {
    *outW = contentH * SDL3_SCREEN_W / SDL3_SCREEN_H;
    *outH = actualH;
    *outX = actualX + (actualW - *outW) / 2;
    *outY = actualY;
  }
}

/* Update saved position from current window */
void windowSaveCurrentPosition(void) {
  SDL_Window *win = sdl3DrawGetWindow();
  if (!win) return;
  /* A fullscreen window's position is the display's, not the player's, so the
     remembered position has to survive going fullscreen and coming back. */
  if (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) return;
  SDL_GetWindowPosition(win, &s_windowX, &s_windowY);
}

/* Cardinal content widths.
   We only define width constants, not height, because:
   - Width = exact multiple of SDL3_SCREEN_W (515)
   - Height = (multiple of SDL3_SCREEN_H) + menu bar
   - Menu bar height can vary with Windows DPI scaling and font settings
   - So we detect cardinal zoom by width alone, which is stable */
#define CARDINAL_1X_W (1 * SDL3_SCREEN_W)
#define CARDINAL_2X_W (2 * SDL3_SCREEN_W)
#define CARDINAL_3X_W (3 * SDL3_SCREEN_W)
#define CARDINAL_4X_W (4 * SDL3_SCREEN_W)

/* Returns the cardinal zoom (1-4) if width matches exactly, or 0 for Custom */
static BYTE detectCardinalZoom(int w, int h) {
  (void)h;  /* Height varies with menu bar, only check width */
  if (w == CARDINAL_1X_W) return ZOOM_FACTOR_NORMAL;
  if (w == CARDINAL_2X_W) return ZOOM_FACTOR_DOUBLE;
  if (w == CARDINAL_3X_W) return ZOOM_FACTOR_TRIPLE;
  if (w == CARDINAL_4X_W) return ZOOM_FACTOR_QUAD;
  return ZOOM_FACTOR_CUSTOM;
}

/* Last applied zoom and window dimensions - to skip redundant changes */
static BYTE s_lastZoom = 255;
static int s_lastWinW = 0;
static int s_lastWinH = 0;

void windowZoomChange(BYTE amount, bool fromDragResize) {
  /* Get current window dimensions */
  int curW = 0, curH = 0;
  SDL_Window *curWin = sdl3DrawGetWindow();
  if (curWin) {
    SDL_GetWindowSize(curWin, &curW, &curH);
  }

  /* Skip if dimensions unchanged from last time (no actual resize happened)
     Only applies to resize-triggered changes, not menu selections.
     Don't change zoomFactor - just exit without doing anything. */
  if (fromDragResize && curW == s_lastWinW && curH == s_lastWinH && curW > 0) {
    return;
  }

  if (amount == zoomFactor) {
    return;
  }

  /* Save custom window position and size if currently in custom mode.
     Save CORRECTED size (proper aspect ratio) so maximize doesn't corrupt saved size.
     Find the largest aspect-correct size that FITS WITHIN the actual window.
     Also save centered position for the corrected size.
     BUT: don't save if the current size is actually a cardinal size (bug recovery). */
  if (zoomFactor == ZOOM_FACTOR_CUSTOM) {
    SDL_Window *win = sdl3DrawGetWindow();
    /* A fullscreen size and origin belong to the display, not to the player,
       so they must never overwrite the remembered windowed geometry. */
    if (win && !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)) {
      int savW, savH, savX, savY;
      SDL_GetWindowPosition(win, &savX, &savY);
      SDL_GetWindowSize(win, &savW, &savH);
      /* Don't save cardinal sizes as "custom" */
      bool isCardinal = (savW == 1 * SDL3_SCREEN_W || savW == 2 * SDL3_SCREEN_W ||
                         savW == 3 * SDL3_SCREEN_W || savW == 4 * SDL3_SCREEN_W);
      if (!isCardinal) {
        int corrW, corrH, corrX, corrY;
        windowComputeAspectCorrectSize(savW, savH, savX, savY, &corrW, &corrH, &corrX, &corrY);
        s_customWinW = corrW; s_customWinH = corrH; s_customWinX = corrX; s_customWinY = corrY;
      }
    }
  }

  /* For custom mode, compute ceiling integer zoom from the target window size.
     Use CURRENT window size (for resize-triggered switch) or saved custom size (for menu). */
  BYTE internalZoom;
  int targetW = 0, targetH = 0;
  if (amount == ZOOM_FACTOR_CUSTOM) {
    if (fromDragResize) {
      /* Use current window size (user just dragged to this size) */
      SDL_Window *win = sdl3DrawGetWindow();
      /* Fullscreen geometry isn't the player's — see the custom-mode capture
         above. */
      if (win && !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)) {
        int curX, curY;
        SDL_GetWindowSize(win, &targetW, &targetH);
        SDL_GetWindowPosition(win, &curX, &curY);
        /* Save this as the new custom size (only if it's not a cardinal size).
           Save CORRECTED size so maximize doesn't corrupt saved size. */
        bool isCardinal = (targetW == 1 * SDL3_SCREEN_W || targetW == 2 * SDL3_SCREEN_W ||
                           targetW == 3 * SDL3_SCREEN_W || targetW == 4 * SDL3_SCREEN_W);
        if (!isCardinal && targetW > 0) {
          int corrW, corrH, corrX, corrY;
          windowComputeAspectCorrectSize(targetW, targetH, curX, curY, &corrW, &corrH, &corrX, &corrY);
          s_customWinW = corrW; s_customWinH = corrH; s_customWinX = corrX; s_customWinY = corrY;
        }
      }
    }
    /* Use saved custom size when coming from menu (or default 2x if none saved) */
    if (targetW <= 0) {
      targetW = s_customWinW > 0 ? s_customWinW : (2 * SDL3_SCREEN_W);
      targetH = s_customWinH > 0 ? s_customWinH : (2 * SDL3_SCREEN_H + MENU_BAR_HEIGHT);
    }
    int contentH = targetH - MENU_BAR_HEIGHT;  /* Subtract menu bar */
    int zoomW = (targetW + SDL3_SCREEN_W - 1) / SDL3_SCREEN_W;
    int zoomH = (contentH + SDL3_SCREEN_H - 1) / SDL3_SCREEN_H;
    internalZoom = (BYTE)((zoomW > zoomH) ? zoomW : zoomH);
    if (internalZoom < 1) internalZoom = 1;
  } else {
    internalZoom = amount;
  }

  /* Skip recreate if internal zoom isn't changing (avoids flash) */
  int currentInternal = sdl3DrawGetZoomFactor();
  if (currentInternal == internalZoom && sdl3DrawGetWindow() != NULL) {
    /* Still need to resize window for cardinal sizes if not already at that size */
    SDL_Window *win = sdl3DrawGetWindow();
    if (amount != ZOOM_FACTOR_CUSTOM && win) {
      int cardinalW = internalZoom * SDL3_SCREEN_W;
      int cardinalH = internalZoom * SDL3_SCREEN_H + MENU_BAR_HEIGHT;
      int nowW, nowH;
      SDL_GetWindowSize(win, &nowW, &nowH);
      if (nowW != cardinalW || nowH != cardinalH) {
        /* Get the display where the window currently is */
        SDL_DisplayID dispID = SDL_GetDisplayForWindow(win);
        SDL_Rect usable;
        usable = getDefaultDisplayBounds();
        if (dispID) SDL_GetDisplayUsableBounds(dispID, &usable);
        /* Center on that display */
        int centeredX = usable.x + (usable.w - cardinalW) / 2;
        int centeredY = usable.y + (usable.h - cardinalH) / 2;
        SDL_SetWindowSize(win, cardinalW, cardinalH);
        SDL_SetWindowPosition(win, centeredX, centeredY);
      }
    }
    /* Record final state and detect if we landed on a cardinal size */
    if (win) {
      SDL_GetWindowSize(win, &s_lastWinW, &s_lastWinH);
      BYTE detectedZoom = detectCardinalZoom(s_lastWinW, s_lastWinH);
      if (detectedZoom != ZOOM_FACTOR_CUSTOM) {
        amount = detectedZoom;
      }
    }
    windowSetZoomFactor(amount);
    s_lastZoom = amount;
    return;
  }

  drawBusy = TRUE;

  /* Capture the display where the window currently is, BEFORE cleanup destroys it */
  SDL_Rect savedDisplayBounds;
  savedDisplayBounds = getDefaultDisplayBounds();
  {
    SDL_Window *oldWin = sdl3DrawGetWindow();
    if (oldWin) {
      SDL_DisplayID dispID = SDL_GetDisplayForWindow(oldWin);
      if (dispID) SDL_GetDisplayUsableBounds(dispID, &savedDisplayBounds);
    }
  }

  sdl3DrawSetReconfigureGuard(true);
  clientMutexWaitFor();

  {
    SDL_Window *win = sdl3DrawGetWindow();

    if (win) {
      /* All modes are resizable - resizing in fixed mode auto-switches to Custom */
      SDL_SetWindowResizable(win, true);

      if (amount == ZOOM_FACTOR_CUSTOM) {
        if (fromDragResize && curW > 0 && curH > 0) {
          /* Use the size user just dragged to */
          SDL_SetWindowSize(win, curW, curH);
        } else {
          /* Restore saved custom position and size (default: 2x + menu bar) */
          int restoreW = s_customWinW > 0 ? s_customWinW : (2 * SDL3_SCREEN_W);
          int restoreH = s_customWinH > 0 ? s_customWinH : (2 * SDL3_SCREEN_H + MENU_BAR_HEIGHT);
          SDL_SetWindowSize(win, restoreW, restoreH);
          if (s_customWinX != SDL_WINDOWPOS_CENTERED) {
            SDL_SetWindowPosition(win, s_customWinX, s_customWinY);
            windowEnsureOnScreen(win);
          }
        }
      } else {
        /* Cardinal mode: center on the display where the old window was */
        int cardW = internalZoom * SDL3_SCREEN_W;
        int cardH = internalZoom * SDL3_SCREEN_H + MENU_BAR_HEIGHT;
        int centeredX = savedDisplayBounds.x + (savedDisplayBounds.w - cardW) / 2;
        int centeredY = savedDisplayBounds.y + (savedDisplayBounds.h - cardH) / 2;
        SDL_SetWindowSize(win, cardW, cardH);
        SDL_SetWindowPosition(win, centeredX, centeredY);
      }
      SDL_ShowWindow(win);
    }

    /* Rebuild zoom-dependent assets against the live renderer (no window /
       renderer teardown). Cardinal passes the explicit integer zoom; Custom
       passes 0 so the rebuild derives the zoom from the just-applied window
       size, matching the per-frame adapt path. */
    if (amount == ZOOM_FACTOR_CUSTOM) {
      sdl3DrawReconfigureZoom(0);
    } else {
      sdl3DrawReconfigureZoom(internalZoom);
    }
  }

  clientMutexRelease();
  sdl3DrawSetReconfigureGuard(false);
  drawBusy = FALSE;

  /* Record final state and detect if we landed on a cardinal size */
  SDL_Window *finalWin = sdl3DrawGetWindow();
  if (finalWin) {
    SDL_GetWindowSize(finalWin, &s_lastWinW, &s_lastWinH);
    BYTE detectedZoom = detectCardinalZoom(s_lastWinW, s_lastWinH);
    if (detectedZoom != ZOOM_FACTOR_CUSTOM) {
      amount = detectedZoom;  /* Use detected cardinal */
    }
  }
  windowSetZoomFactor(amount);
  s_lastZoom = amount;
}

/* -------------------------------------------------------
 * Frame rate
 *
 * Sets the choice of the Frame rate setting. newFrameRate is a FrameLimit
 * (frame_pacing.h); a value outside the four choices is taken as Match
 * display. During a game the choice applies at once; outside one it is kept
 * for the next game. Calling this again with the current choice applies it
 * again, which is what a change of display or of display mode needs, since
 * applying reads the display's refresh rate. setTimer is not used.
 * ------------------------------------------------------- */
void windowSetFrameRate(int newFrameRate, bool setTimer) {
  (void)setTimer;
  if (newFrameRate < FRAME_LIMIT_DISPLAY || newFrameRate > FRAME_LIMIT_UNLIMITED) {
    newFrameRate = FRAME_LIMIT_DISPLAY;
  }
  frameRate = newFrameRate;
  frameLimitSetChoice((FrameLimit)frameRate);
}

/* -------------------------------------------------------
 * Menu command handlers — called directly by sdl3imgui.cpp
 * instead of posting WM_COMMAND. No HWND/HMENU needed.
 * ------------------------------------------------------- */

void windowLetterboxBarsGray_toggle(void) {
  letterboxBarsGray = !letterboxBarsGray;
  gameFrontSaveCurrentPrefs();
}

/* Turn app full screen on or off from the screens outside a game. In a game
   the File-menu item drives the in-window map view instead, which carries the
   flag with it, so there is only ever one path per surface.
   SDL_SetWindowFullscreen is asynchronous on Wayland and X11 and the caller
   re-enters its dialog immediately, which reads and writes the window
   position; without the wait the compositor can apply the transition on top
   of that and clobber both. */
void windowFullScreenChoose(bool on) {
  gameFrontFullScreen = on;
  SDL_Window *win = sdl3DrawGetWindow();
  if (win) {
    SDL_SetWindowFullscreen(win, on);
    SDL_SyncWindow(win);
  }
  gameFrontSaveCurrentPrefs();
}

/* windowSmoothScrolling_toggle is in client_frontend_common.c. */

void windowSoundEffects_toggle(void) {
  soundEffects = !soundEffects;
}

void windowPositionalSound_toggle(void) {
  positionalSound = !positionalSound;
}

void windowBackgroundSoundChange_toggle(void) {
  backgroundSound = !backgroundSound;
  if (soundEffects == TRUE) {
    soundKeepalive(backgroundSound ? useSoundKeepalive : FALSE);
  }
}

void windowSoundKeepalive(void) {
  useSoundKeepalive = !useSoundKeepalive;
  if (soundEffects == TRUE && soundIsPlayable() == TRUE) {
    soundKeepalive(useSoundKeepalive);
  }
}

/* The in-game menu, the macOS menu bar and the settings dialog all come here
 * for the game sounds. */
void windowSetSoundVolume(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  soundVolume = pct;
  soundSetEffectsVolume(pct);
}

/* Master reaches the mixer and the voice module separately: voice has its own
 * streams and its own gain, and nothing downstream of here covers both. */
void windowSetMasterVolume(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  windowMasterVolume = pct;
  soundSetMasterVolume(pct);
  voiceSetMasterVolume((float)pct / 100.0f);
}

/* The voice settings façade (windowSetVoice* and friends) is in
 * voice_settings.c, which the iOS client compiles as well. */

/* windowMenuAllowNewPlayers_toggle and the five message toggles are in
 * client_frontend_common.c, shared with the web and iOS. */

void windowLabelOwnTank_toggle(ClientSim *cs) {
  labelSelf = !labelSelf;
  if (cs) clientSimSetLabelOwnTank(cs, labelSelf);
}

void windowSetMessageLabelLen(ClientSim *cs, labelLen newLen) {
  labelMsg = newLen;
  if (cs) clientSimSetLabelMessage(cs, labelMsg);
}

void windowSetTankLabelLen(ClientSim *cs, labelLen newLen) {
  labelTank = newLen;
  if (cs) clientSimSetLabelTankLabel(cs, labelTank);
}

void windowNewGame(void) {
  winboloQuit = FALSE;
  finishedLoop = TRUE;
}

void windowQuit(void) {
  winboloQuit = TRUE;
}

/* -------------------------------------------------------
 * Window show/hide stubs (info panels are ImGui windows)
 * ------------------------------------------------------- */
void windowShowGameInfo(windowShowRequest req) {
  sdl3ImguiShowGameInfo(req == wsrOpen);
}

void windowShowSysInfo(windowShowRequest req) {
  sdl3ImguiShowSysInfo(req == wsrOpen);
}

void windowShowNetInfo(windowShowRequest req) {
  sdl3ImguiShowNetInfo(req == wsrOpen);
}

void windowShowSetPlayerName(windowShowRequest req) {
  /* Handled directly by sdl3imgui.cpp s_showChangeName */
  (void)req;
}

void windowShowSendMessages(windowShowRequest req) {
  sdl3ImguiShowSendMsg(req == wsrOpen);
}

void windowShowSetKeys(windowShowRequest req) {
  if (req == wsrOpen) {
    sdl3ImguiShowKeySetup();
  }
}

void windowShowAboutBox(void) {
  /* Handled directly by sdl3imgui.cpp s_showAbout */
}

bool windowShowAllianceRequest(void) {
  return showAllianceReq;
}

void windowDisableSound(void) {
  soundEffects = FALSE;
  useSoundKeepalive = FALSE;
}

bool windowGetBackgroundSound(void) {
  return backgroundSound;
}

void windowRedrawAll(ClientSim *cs) {
  if (statusDrawHeld()) return;
  clientMutexWaitFor();
  sdl3DrawRedrawAll(cs, clientSimGetCurrentBuildSelect(cs), NULL, showPillLabels, showBaseLabels);
  clientMutexRelease();
}

/* Save-map dialog state.  File scope because the dialog is asynchronous: the
   callback publishes a result that windowSaveMapPoll picks up on a later
   frame, so the state has to outlive windowSaveMap.  One native save dialog at
   a time.

   SDL runs the callback on a worker thread on Windows and on the Linux zenity
   backend, so `done` is the publication point — path and ok are written first
   and the atomic store releases them to the poll. */
typedef struct {
  char path[FILENAME_MAX];
  int ok;                  /* 1 = user picked a file (callback side) */
  SDL_AtomicInt done;      /* 0 = waiting, 1 = path/ok published */
  bool pending;            /* main thread: a dialog is outstanding */
  /* The ClientSim the save was asked for.  Compared, never dereferenced: a
     lost connection tears the sim down and gameFrontStart builds a new one,
     and a result that lands after that belongs to a game that is gone. */
  const ClientSim *owner;
} SaveMapState;

static SaveMapState saveMapState;

static void SDLCALL saveMapCallback(void *userdata,
                                     const char * const *filelist,
                                     int filter) {
  SaveMapState *st = (SaveMapState *)userdata;
  (void)filter;
  if (filelist && filelist[0]) {
    strncpy(st->path, filelist[0], FILENAME_MAX - 1);
    st->path[FILENAME_MAX - 1] = '\0';
    st->ok = 1;
  }
  /* Published last; the poll reads path and ok only after seeing this. */
  SDL_SetAtomicInt(&st->done, 1);
}

/* -------------------------------------------------------
 * windowSaveMapPoll — pick up an answered save-map dialog
 *
 * Called once per frame from the main loop.  The write and its error box run
 * here rather than in the callback because both touch the sim and ImGui, and
 * the callback is not guaranteed to be on the main thread.
 * ------------------------------------------------------- */
static void windowSaveMapPoll(ClientSim *cs) {
  if (!saveMapState.pending || !SDL_GetAtomicInt(&saveMapState.done)) {
    return;
  }
  saveMapState.pending = FALSE;
  windowSaveDialogPause(cs, FALSE);

  /* A result for a sim that has since gone is dropped rather than written
     against whatever replaced it. */
  if (saveMapState.owner != cs) {
    return;
  }
  if (saveMapState.ok && clientSaveMap(cs, saveMapState.path) == FALSE) {
    imguiMessageBoxEx(DIALOG_BOX_TITLE, langGetText(STR_WBERR_SAVEMAP),
                      IMGUI_MSG_ERROR, IMGUI_MSG_OK);
  }
}

void windowSaveMap(ClientSim *cs) {
  if (uiShouldUseControllerMode()) {
    /* Controller path: the native save dialog is mouse-only, so auto-name
       the map into a writable per-user directory and confirm with a box. */
    char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
    if (!prefDir) {
      imguiMessageBoxEx(DIALOG_BOX_TITLE, langGetText(STR_WBERR_SAVEMAP),
                        IMGUI_MSG_ERROR, IMGUI_MSG_OK);
      return;
    }

    /* The name and the save itself are shared with iOS. */
    char mapsDir[FILENAME_MAX];
    snprintf(mapsDir, sizeof(mapsDir), "%smaps", prefDir);
    SDL_free(prefDir);
    clientFrontSaveMapAutoNamed(cs, mapsDir);
    return;
  }

  /* Desktop/mouse path: native save-file dialog, shown and returned from
     immediately.  Waiting here would stop the main loop, and the main loop is
     what pumps the client transport (clientFrontRunTickStep), so a player
     browsing for a folder is dropped by the server after
     CLIENT_TIMEOUT_TICKS — ten seconds.  windowSaveMapPoll picks the answer
     up on a later frame instead.

     One dialog at a time: the four menu entries that reach here (three in
     sdl3imgui.cpp, plus File > Save Map on the macOS native bar) stay enabled
     and simply do nothing while one is open. */
  if (saveMapState.pending) {
    return;
  }

  SDL_DialogFileFilter filters[] = {
    { "Map Files", "map" },
  };

  saveMapState.path[0] = '\0';
  saveMapState.ok = 0;
  saveMapState.owner = cs;
  saveMapState.pending = TRUE;
  SDL_SetAtomicInt(&saveMapState.done, 0);

  windowSaveDialogPause(cs, TRUE);
  nativeDialogShowSaveFile(saveMapCallback, &saveMapState, sdl3DrawGetWindow(),
                           filters, 1, NULL);
}

void windowButtonAdd(int keyCode) {
  (void)keyCode;
}

void windowButtonRemove(int keyCode) {
  (void)keyCode;
}

void windowMouseClick(int xWin, int yWin, int xPos, int yPos) {
  (void)xWin;
  (void)yWin;
  (void)xPos;
  (void)yPos;
  /* Building selection is handled by sdl3imgui.cpp building selection panel */
}

/* -------------------------------------------------------
 * Frontend callbacks — called by backend (bolo engine)
 * ------------------------------------------------------- */

void frontEndDrawMainScreen(ClientSim *cs, screen *value, screenMines *mineView, screenTanks *tks,
                            screenGunsight *gs, screenBullets *sBullet, screenLgm *lgms,
                            int32_t srtDelay, bool isPillView, int edgeX, int edgeY) {
  if (drawBusy == FALSE) {
    BYTE cursorX = 0, cursorY = 0;
    bool showCursor = false;
    bool cursorFaint = false;

    /* None of the classic pointer plumbing applies while the overview owns
     * the window: the 15x15 cell mapping corresponds to nothing on screen,
     * and the overview drives the shared build cursor from absolute map
     * coordinates of its own. The 3D view over the classic play field is the
     * same: it picks the square under the pointer from its own picture. */
    if (!sdl3DrawIsOverviewInWindow() && !sdl3DrawIsScene3dInClassic()) {
      /* Carry the mouse pointer along with the map as the view scrolls, so it
       * stays over the square it was on (and so over the build selection)
       * and a click or a nudge of the mouse doesn't jump the selection to
       * whatever has scrolled under a pointer left where it was. Not while
       * the pointer is over an ImGui overlay (the vote widget, alliance
       * requests) — dragging it out from under a click there loses the click.
       * WantCaptureMouse alone is a frame late for that (this runs before
       * the ImGui frame), so the pointer's current position is hit-tested
       * against the overlays on screen as well. Nor when the game isn't the
       * window the player is using, nor while
       * the smart-ping pie is open: it takes the mouse's motion straight from
       * SDL without raising ImGui's capture flag, and picks its wedge from
       * where the pointer is, so carrying the pointer would change the ping.
       *
       * Once the square is carried off the view the pointer is pushed off
       * after it, and the square stops being the target: a click with the
       * pointer off the view builds nothing. */
      {
        SDL_Window *win = sdl3DrawGetWindow();
        bool allowWarp = win != NULL && !uiModeIsTablet() &&
                         !sdl3ImguiWantCaptureMouse() &&
                         !sdl3ImguiMouseOverWindow() &&
                         !pingOverlayIsMenuOpen() &&
                         SDL_GetMouseFocus() == win &&
                         (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) != 0;
        BYTE lostX = 0, lostY = 0;
        if (cursorFollowView(clientSimGetXOffset(cs), clientSimGetYOffset(cs),
                             clientSimGetSubPosX(cs), clientSimGetSubPosY(cs),
                             allowWarp, &lostX, &lostY)) {
          buildCursorDropTarget(lostX, lostY);
        }
      }

      /* Refresh cursor cell every frame: the autoscroll sub-tile offset
       * changes per tick, so the visually-rendered tile under a stationary
       * mouse changes too. cursorPos re-derives the cell from the cached
       * mouse pixel + current subPos and stores it in the viewport's
       * cursorPosX/Y, which clientSimGetCursorPos then reads.
       *
       * Note this tracks where the POINTER is, which is not the same thing
       * as the build selection — that is the build cursor's latched map tile
       * (see buildCursorResolveReticle below), which only hand movement
       * moves. The follow above keeps them together while it can; they
       * part company when it can't (the view jumped, or the pointer was
       * over an overlay as the view scrolled). */
      {
        BYTE cx = 0, cy = 0;
        if (cursorPos(NULL, &cx, &cy, clientSimGetSubPosX(cs), clientSimGetSubPosY(cs))) {
          clientSimSetCursorPos(cs, cx, cy);
        } else {
          clientSimSetCursorPos(cs, 0, 0);
        }
      }
      showCursor = clientSimGetCursorPos(cs, &cursorX, &cursorY);

      /* Resolve the reticle from the shared build cursor so what is drawn and
         what a build click dispatches to are the same square by construction. */
      showCursor = buildCursorResolveReticle(cs, showCursor, cursorX, cursorY,
                                             &cursorX, &cursorY, &cursorFaint);
    }
    sdl3DrawSetCursorFaint(cursorFaint);

    sdl3DrawMainScreen(cs, value, mineView, tks, gs, sBullet, lgms,
                       NULL, showPillLabels, showBaseLabels,
                       srtDelay, isPillView, edgeX, edgeY,
                       showCursor, cursorX, cursorY);
    statusDrawHoldRepainted(&statusHold);
  }
}

void frontEndUpdateTankStatusBars(ClientSim *cs, BYTE shells, BYTE mines, BYTE armour, BYTE trees) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
  BYTE fullShells, fullMines, fullArmour, fullTrees;
  clientSimGetTankFullStats(cs, &fullShells, &fullMines, &fullArmour, &fullTrees);
  sdl3DrawStatusTankBars(0, 0, shells, mines, armour, trees,
                         fullShells, fullMines, fullArmour, fullTrees);
  /* The same armour, for the smoke from the player's own tank in the 3D
     view. */
  sdl3DrawSetOwnArmour(armour, fullArmour);
  clientFrontCpuEnd();
}

void frontEndPlaySound(ClientSim *cs, sndEffects value) {
  frontEndPlaySoundPan(cs, value, SOUND_GAIN_UNITY, SOUND_GAIN_UNITY);
}

void frontEndPlaySoundPan(ClientSim *cs, sndEffects value,
                          uint16_t gainL, uint16_t gainR) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  if (soundEffects == TRUE) {
    /* The player has turned positional sound off, so every sound plays
       centred; the near/far variant is already chosen. */
    if (!positionalSound) {
      gainL = SOUND_GAIN_UNITY;
      gainR = SOUND_GAIN_UNITY;
    }
    soundPlayEffectPan(value, gainL, gainR);
  }
}

void windowPlaySound(sndEffects value) {
  if (soundEffects == TRUE) {
    soundPlayEffect(value);
  }
}

void frontEndStatusPillbox(ClientSim *cs, BYTE pillNum, pillAlliance pb) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  /* Redundant with the per-frame render pass, which repaints every pill icon
     from sim state on the render thread (sdl3DrawMainScreen). This callback
     also fires on the server-tick thread, where touching the renderer races
     the main-thread present, so defer to the next frame when off it. */
  if (!sdl3DrawOnRenderThread()) return;
  if (statusDrawHeld()) return;
  sdl3DrawStatusPillbox(pillNum, pb, showPillLabels);
  sdl3DrawCopyPillsStatus(0, 0);
}

void frontEndStatusTank(ClientSim *cs, BYTE tankNum, tankAlliance ts) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  /* See frontEndStatusPillbox — repainted every frame from sim state; skip
     the direct draw when off the render thread. */
  if (!sdl3DrawOnRenderThread()) return;
  if (statusDrawHeld()) return;
  sdl3DrawStatusTank(tankNum, ts);
  sdl3DrawCopyTanksStatus(0, 0);
}

void frontEndMessages(ClientSim *cs, char *top, char *bottom) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  if (drawBusy == FALSE) {
    clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
    sdl3DrawMessages(0, 0, top, bottom);
    clientFrontCpuEnd();
  }
}

void frontEndKillsDeaths(ClientSim *cs, int kills, int deaths) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  if (drawBusy == FALSE) {
    clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
    sdl3DrawKillsDeaths(0, 0, kills, deaths);
    clientFrontCpuEnd();
  }
}

void frontEndStatusBase(ClientSim *cs, BYTE baseNum, baseAlliance bs) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  /* Redundant with the per-frame render pass, which repaints every base icon
     from sim state on the render thread (sdl3DrawMainScreen). This callback
     also fires on the server-tick thread (e.g. base capture / alliance change
     applied during serverInstanceTick) where touching the renderer races the
     main-thread present — the crash in issue. Defer to the next frame. */
  if (!sdl3DrawOnRenderThread()) return;
  if (statusDrawHeld()) return;
  sdl3DrawStatusBase(baseNum, bs, showBaseLabels);
  sdl3DrawCopyBasesStatus(0, 0);
}

void frontEndUpdateBaseStatusBars(ClientSim *cs, BYTE shells, BYTE mines, BYTE armour) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
  BYTE fullShells, fullMines, fullArmour;
  clientSimGetBaseFullStats(cs, &fullShells, &fullMines, &fullArmour);
  sdl3DrawStatusBaseBars(0, 0, shells, mines, armour,
                         fullShells, fullMines, fullArmour, FALSE);
  clientFrontCpuEnd();
}

void frontEndManStatus(ClientSim *cs, bool isDead, TURNTYPE angle) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
  clientMutexWaitFor();
  sdl3DrawSetManStatus(0, 0, isDead, angle);
  clientMutexRelease();
  clientFrontCpuEnd();
}

void frontEndManClear(ClientSim *cs) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
  clientMutexWaitFor();
  sdl3DrawSetManClear();
  sdl3DrawCopyManStatus(0, 0);
  clientMutexRelease();
  clientFrontCpuEnd();
}

void frontEndDrawDownload(ClientSim *cs, bool justBlack) {
  if (drawBusy == FALSE) {
    clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
    sdl3DrawDownloadScreen(cs, NULL, justBlack);
    statusDrawHoldRepainted(&statusHold);
    clientFrontCpuEnd();
  }
}

void frontEndDrawReturningToLobby(ClientSim *cs) {
  if (drawBusy == FALSE) {
    clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
    sdl3DrawReturningToLobby(cs);
    statusDrawHoldRepainted(&statusHold);
    clientFrontCpuEnd();
  }
}

void frontEndAudioReturningToLobby(bool active) {
  soundSetReturningToLobby(active);
}

/* frontEndGameOver is in client_frontend_common.c; these are this driver's
   parts of it. Every time-limit game over leaves the game here. */
bool windowGameOverEndsGame(ClientSim *cs) {
  (void)cs;
  return TRUE;
}

void windowGameOverStopTicks(void) {
  SDL_RemoveTimer(timerGameID);
  timerGameID = 0;
}

void windowGameOverLeave(void) {
  winboloQuit = TRUE;
}

/* frontEndSetActiveClientSim and the active-sim test the callbacks here make
   (clientFrontIsActiveUiSim) come from client_frontend_common.c. */

void frontEndClearPlayer(struct ClientSim *cs, playerNumbers value) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  sdl3ImguiClearPlayer((unsigned char)value);
}

void frontEndSetPlayer(ClientSim *cs, playerNumbers value, char *str, const char *countryCode, uint16_t ping, uint8_t clientType, uint8_t clientFlags) {
  char cc[3];
  if (!clientFrontIsActiveUiSim(cs)) return;
  if (!clientSimIsRunning(cs)) {
    cc[0] = 'X'; cc[1] = 'X'; cc[2] = '\0';
    sdl3ImguiSetPlayer((unsigned char)value, str, cc);
    return;
  }
  /* Defensive: callers may pass "" (a 1-byte string literal) when the
   * country code is unknown, so reading [1] unconditionally would walk
   * off the end. Substitute 'X' for missing chars to match the
   * not-running fallback above. */
  cc[0] = countryCode[0] ? countryCode[0] : 'X';
  cc[1] = (countryCode[0] && countryCode[1]) ? countryCode[1] : 'X';
  cc[2] = '\0';
  WB_LOG_DEBUG(WB_LOG_CAT_GUI, "[FLAGS] frontEndSetPlayer: player=%d name='%s' cc='%s' (0x%02X 0x%02X)", (int)value, str, cc, (unsigned char)cc[0], (unsigned char)cc[1]);
  sdl3ImguiSetPlayer((unsigned char)value, str, cc);
  sdl3ImguiUpdatePlayerMeta((unsigned char)value, ping, clientType, clientFlags);
}

void frontEndUpdatePlayerPing(ClientSim *cs, playerNumbers value, uint16_t ping) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  if (!clientSimIsRunning(cs)) return;
  sdl3ImguiUpdatePlayerPing((unsigned char)value, ping);
}

void frontEndUpdatePlayerFlags(ClientSim *cs, playerNumbers value,
                               uint8_t clientType, uint8_t clientFlags) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  sdl3ImguiUpdatePlayerFlags((unsigned char)value, clientType, clientFlags);
}

void frontEndSetPlayerCheckState(struct ClientSim *cs, playerNumbers value, bool isChecked) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  sdl3ImguiSetPlayerCheckState((unsigned char)value, isChecked);
}

void frontEndApplyLocalTankPrefs(struct ClientSim *cs) {
  extern bool useAutoslow;
  extern bool useAutohide;
  if (cs == NULL) return;
  clientSimSetTankAutoSlowdown(cs, useAutoslow);
  clientSimSetTankAutoHideGunsight(cs, useAutohide);
}

/* -------------------------------------------------------
 * frontEndShowAllianceRequest — called from network thread
 * ------------------------------------------------------- */
void frontEndShowAllianceRequest(char *playerName, BYTE playerNum) {
  if (showAllianceReq) {
    sdl3ImguiShowAllianceRequest(playerName, playerNum);
  }
}

/* -------------------------------------------------------
 * Tick counter for server cheat prevention
 * ------------------------------------------------------- */
time_t serverMainGetTicks(void) {
  return ticks;
}

/* -------------------------------------------------------
 * windowsGetTicks — monotonic tick counter for network.c
 * ------------------------------------------------------- */
time_t windowsGetTicks(void) {
  return ticks;
}

/* -------------------------------------------------------
 * windowAllowPlayerNameChange — enable/disable name change
 * In ImGui there is no per-menu-item graying; the ImGui
 * layer handles this via state flags. No-op here.
 * ------------------------------------------------------- */
void windowAllowPlayerNameChange(bool allow) {
  (void)allow;
}

/* -------------------------------------------------------
 * frontEndEnableRequestAllyMenu / frontEndEnableLeaveAllyMenu
 * Menu item enable/disable — no-op in ImGui build.
 * ------------------------------------------------------- */
void frontEndEnableRequestAllyMenu(bool enabled) {
  (void)enabled;
}

void frontEndEnableLeaveAllyMenu(bool enabled) {
  (void)enabled;
}

/* -------------------------------------------------------
 * frontEndShowGunsight — auto show/hide gunsight callback
 * ------------------------------------------------------- */
void frontEndShowGunsight(ClientSim *cs, bool isShown) {
  if (!clientFrontIsActiveUiSim(cs)) return;
  showGunsight = !isShown;
  clientSimSetGunsight(cs, showGunsight);
}

/* -------------------------------------------------------
 * winboloCC — coin check (Win32-only anti-cheat).
 * No-op on SDL3 — EnumWindows is Windows-specific.
 * ------------------------------------------------------- */
int winboloCC(void) {
  return 0;
}

/* -------------------------------------------------------
 * dialogAllianceCreate / dialogAllianceDestroy / dialogAllianceSetName
 * Alliance dialog is now an ImGui panel — these just
 * delegate to the sdl3imgui alliance request API.
 * ------------------------------------------------------- */
void *dialogAllianceCreate(void) {
  return NULL;
}

void dialogAllianceDestroy(void *dlg) {
  (void)dlg;
}

void dialogAllianceSetName(char *playerName, BYTE playerNum) {
  if (playerName != NULL) {
    sdl3ImguiShowAllianceRequest(playerName, playerNum);
  }
}

/* -------------------------------------------------------
 * winUtilWBSubDirExist — cross-platform directory check
 * Checks if a subdirectory exists. On success, modifies
 * subDirName to the full path (prepends exe directory).
 * ------------------------------------------------------- */
#include <sys/stat.h>

bool winUtilWBSubDirExist(char *subDirName) {
#ifdef _WIN32
  /* On Windows, get the directory of the running executable */
  char exePath[FILENAME_MAX];
  char fullPath[FILENAME_MAX];
  DWORD len = GetModuleFileNameA(NULL, exePath, FILENAME_MAX);
  unsigned int i;
  struct _stat st;

  if (len == 0) return FALSE;

  /* Strip the executable name to get the directory */
  i = (unsigned int)len;
  while (i > 0 && exePath[i] != '\\' && exePath[i] != '/') {
    i--;
  }
  exePath[i + 1] = '\0';

  snprintf(fullPath, FILENAME_MAX, "%s%s", exePath, subDirName);

  if (_stat(fullPath, &st) == 0 && (st.st_mode & _S_IFDIR)) {
    strcpy(subDirName, fullPath);
    return TRUE;
  }
  return FALSE;
#else
  struct stat st;
  if (stat(subDirName, &st) == 0 && S_ISDIR(st.st_mode)) {
    return TRUE;
  }
  return FALSE;
#endif
}
