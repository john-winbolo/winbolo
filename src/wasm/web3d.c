/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          web3d
 * Filename:      web3d.c
 * Purpose:
 *   The 3D view in the web client. In a game the player's
 *   3D view key (F3 unless Key Setup changes it) switches
 *   between it and the classic view, as described at "the
 *   game's view" below. In a build with
 *   WINBOLO_WEB_GPU_TESTS (src/wasm/CMakeLists.txt), a page
 *   opened with ?gpu3d=<what> asks for more:
 *     shot:<name>=<args>;<name>=<args>...
 *                   draws each picture with the desktop's
 *                   Scene3dShot (src/tools/scene3d_shot.c,
 *                   compiled in with its main renamed), its
 *                   arguments separated by commas (a comma
 *                   inside one written as '~'), and sends
 *                   the PNG it wrote to the test server
 *                   (/__gpu3d/shot?name=), one by one; a
 *                   name is letters, digits, '-', '_' and '.',
 *                   and a picture at most SHOT_MOST_SIDE
 *                   pixels a side
 *     game         the 3D view on from the first game, as if
 *                   the key had been pressed
 *   The value may also hold, anywhere in it: low, medium or
 *   high for that quality (the player's, from Settings, 3D
 *   Renderer, otherwise); tiles for the ground from the
 *   classic tiles; gputime for the GPU time of each render
 *   pass in the page's globalThis.wbGpuTime; nomirror for the
 *   float copies of depth textures not brought up to date (the
 *   picture is then wrong, for timing the frame without them);
 *   msaa1 for one sample a pixel rather than four; debug for
 *   every line of the GPU layer; together for the pipelines
 *   handed to the browser all at once rather than one at a
 *   time.
 *   So ?gpu3d=game:medium:tiles, or ?gpu3d=opt:high for the
 *   key to switch to High.
 *   Lines go to the console, and to /__gpu3d/log as well
 *   under shot: or with log in the value; the end to
 *   /__gpu3d/done. The device is the page's WebGPU device
 *   through SDL's GPU functions (sdl_gpu_web.h).
 *********************************************************/

#include "web3d.h"

#include <SDL3/SDL.h>
#include <emscripten.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>

#include "../bolo/public/client_sim.h"
#include "../bolo/public/global.h"
#include "../client_frontend/client_frontend_pause.h"
#include "../gui/clientmutex.h"
#include "../gui/gamefront.h"
#include "../gui/input.h"
#include "../gui/lang.h"
#include "../gui/tiles.h"
#include "../gui/sdl3/build_cursor.h"
#include "../gui/sdl3/flags.h"
#include "../gui/sdl3/sdl3draw.h"
#include "../gui/sdl3/sdl3imgui.h"
#include "../gui/sdl3/sprite_positions.h"
#include "../gui/sdl3/tileloader.h"
#include "../gui/sdl3/dialogs/imgui_keysetup.h"
#include "../gui/sdl3/scene3d/scene3d_camera.h"
#include "../gui/sdl3/scene3d/scene3d_death_hold.h"
#include "../gui/sdl3/scene3d/scene3d_entities.h"
#include "../gui/sdl3/scene3d/scene3d_freecam.h"
#include "../gui/sdl3/scene3d/scene3d_gpu.h"
#include "../gui/sdl3/scene3d/scene3d_models.h"
#include "../gui/sdl3/scene3d/scene3d_overhead.h"
#include "../gui/sdl3/scene3d/scene3d_palette.h"
#include "../gui/sdl3/scene3d/scene3d_prep.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
#include "../gui/sdl3/scene3d_skin_host.h"
#include "../gui/sdl3/view3d_detail.h"
#include "../gui/sdl3/view3d_setting.h"
#include "sdl_gpu_web_internal.h"
#include "webgpu_device.h"
#include "webgpu_page.h"

extern ClientSim *humanSim;

#if defined(WINBOLO_WEB_GPU_TESTS)
/* Scene3dShot's main, renamed by the web build. */
int scene3dShotMain(int argc, char **argv);

/* Scene3dShot's SDL_Quit, which here must leave the game's SDL running. */
void web3dShotQuit(void) {}

EM_JS(int, web3dSettingJs, (char *out, int size), {
  var v = String((typeof Module !== "undefined" && Module.wbGpu3d) || "");
  stringToUTF8(v, out, size);
  return lengthBytesUTF8(v);
});

EM_JS(void, web3dPostJs, (const char *path, const void *data, int size), {
  var body = data ? HEAPU8.slice(data, data + size) : "";
  fetch(UTF8ToString(path), {method: "POST", body: body}).catch(function() {});
});
#endif

EM_JS(double, web3dHeapBytesJs, (void), { return HEAP8.length; });

typedef enum { MODE_UNREAD, MODE_OFF, MODE_SHOT, MODE_GAME } Mode;

static Mode s_mode = MODE_UNREAD;
static char *s_setting;
#if defined(WINBOLO_WEB_GPU_TESTS)
static bool s_done;
static void web3dReadQuality(const char *setting);
#endif

static void say(const char *fmt, ...) {
  char line[1024];
  va_list ap;
  va_start(ap, fmt);
  SDL_vsnprintf(line, sizeof line - 1, fmt, ap);
  va_end(ap);
  printf("[gpu3d] %s\n", line);
#if defined(WINBOLO_WEB_GPU_TESTS)
  /* Sent to the test server too when it is taking pictures or the setting
     asks for the log; a page served by anything else has nowhere to send it. */
  if (s_mode == MODE_SHOT || (s_setting != NULL && SDL_strstr(s_setting, "log") != NULL)) {
    SDL_strlcat(line, "\n", sizeof line);
    web3dPostJs("/__gpu3d/log", line, (int)SDL_strlen(line));
  }
#endif
}

#if defined(WINBOLO_WEB_GPU_TESTS)
static void finish(const char *how) {
  char body[256];
  s_done = true;
  SDL_snprintf(body, sizeof body, "{\"result\": \"%s\"}", how);
  say("done: %s", how);
  web3dPostJs("/__gpu3d/done", body, (int)SDL_strlen(body));
}

#endif

static void readSetting(void) {
  s_mode = MODE_OFF;
#if defined(WINBOLO_WEB_GPU_TESTS)
  int n = web3dSettingJs(NULL, 0);
  if (n > 0) s_setting = SDL_malloc((size_t)n + 1);
  if (s_setting != NULL) {
    web3dSettingJs(s_setting, n + 1);
    if (SDL_strncmp(s_setting, "shot:", 5) == 0) {
      s_mode = MODE_SHOT;
    } else if (SDL_strncmp(s_setting, "game", 4) == 0) {
      s_mode = MODE_GAME;
    }
    web3dReadQuality(s_setting);
  }
#endif
  /* The game's log keeps quiet by default (wb_log.c); the 3D view's own
     lines, its errors above all, are wanted on the console here. */
  SDL_SetLogPriority(SDL_LOG_CATEGORY_RENDER, s_mode == MODE_SHOT
                                                  ? SDL_LOG_PRIORITY_DEBUG
                                                  : SDL_LOG_PRIORITY_WARN);
  /* And the GPU layer's, which names each WebGPU error (sdl_gpu_web.c). */
  SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, SDL_LOG_PRIORITY_WARN);
  if (s_setting != NULL) say("page asked for '%s'", s_setting);
}

/* ---- pictures drawn by Scene3dShot ---- */

#if defined(WINBOLO_WEB_GPU_TESTS)
#define SHOT_DIR "/tmp/gpu3d"
#define SHOT_MOST_ARGS 64
#define SHOT_MOST_SIDE 4096 /* as shotArgsRefused says */
#define SHOT_MOST_NAME 64

/* Whether name will do for a picture's file and the address it is sent
   to: 1 to SHOT_MOST_NAME letters, digits, '-', '_' and '.', and neither
   "." nor "..". */
static bool shotNameFits(const char *name) {
  size_t n = SDL_strlen(name);
  if (n == 0 || n > SHOT_MOST_NAME) return false;
  if (SDL_strcmp(name, ".") == 0 || SDL_strcmp(name, "..") == 0) return false;
  for (const char *c = name; *c != '\0'; c++) {
    bool fits = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                (*c >= '0' && *c <= '9') || *c == '-' || *c == '_' || *c == '.';
    if (!fits) return false;
  }
  return true;
}

/* Why Scene3dShot's arguments from the page are refused, or NULL: the
   picture's file is the page's to name through its name alone (--out and
   --terrain write files), and a picture is at most SHOT_MOST_SIDE pixels
   a side. */
static const char *shotArgsRefused(char **argv, int argc) {
  for (int i = 1; i < argc; i++) {
    if (SDL_strcmp(argv[i], "--out") == 0 || SDL_strcmp(argv[i], "--terrain") == 0) {
      return "it names a file to write";
    }
    if (SDL_strcmp(argv[i], "--size") == 0) {
      int w = 0, h = 0;
      if (i + 1 >= argc || SDL_sscanf(argv[i + 1], "%dx%d", &w, &h) != 2 || w < 1 ||
          h < 1 || w > SHOT_MOST_SIDE || h > SHOT_MOST_SIDE) {
        return "its --size is not 1 to 4096 pixels a side";
      }
    }
  }
  return NULL;
}

/* Sends the PNG Scene3dShot wrote at path to the test server as name. */
static bool sendPicture(const char *name, const char *path) {
  size_t size = 0;
  void *png = SDL_LoadFile(path, &size);
  if (png == NULL) return false;
  char url[256];
  SDL_snprintf(url, sizeof url, "/__gpu3d/shot?name=%s", name);
  web3dPostJs(url, png, (int)size);
  SDL_free(png);
  return true;
}

/* One picture: "<name>=<arg>,<arg>,..." (or the arguments alone, named
   "shot"), drawn by Scene3dShot into SHOT_DIR/<name>.png and sent. */
static bool runShot(char *spec, int index) {
  char *name = "shot";
  char *args = spec;
  char *eq = SDL_strchr(spec, '=');
  char *comma = SDL_strchr(spec, ',');
  if (eq != NULL && (comma == NULL || eq < comma)) {
    *eq = '\0';
    name = spec;
    args = eq + 1;
  }
  if (!shotNameFits(name)) {
    say("shot %d refused: its name is not letters, digits, '-', '_' and '.' (at most %d)",
        index, SHOT_MOST_NAME);
    return false;
  }
  char out[256];
  SDL_snprintf(out, sizeof out, SHOT_DIR "/%s.png", name);
  char *argv[SHOT_MOST_ARGS + 4];
  int argc = 0;
  argv[argc++] = "Scene3dShot";
  char *rest = args;
  while (rest != NULL && *rest != '\0' && argc < SHOT_MOST_ARGS) {
    char *next = SDL_strchr(rest, ',');
    if (next != NULL) *next++ = '\0';
    /* A comma inside an argument is written as '~'. */
    for (char *c = rest; *c != '\0'; c++) {
      if (*c == '~') *c = ',';
    }
    argv[argc++] = rest;
    rest = next;
  }
  const char *refused = shotArgsRefused(argv, argc);
  if (refused != NULL) {
    say("shot %d '%s' refused: %s", index, name, refused);
    return false;
  }
  argv[argc++] = "--out";
  argv[argc++] = out;
  argv[argc] = NULL;
  remove(out);
  say("shot %d '%s': %d argument(s)", index, name, argc - 3);
  double start = emscripten_get_now();
  int code = scene3dShotMain(argc, argv);
  double took = emscripten_get_now() - start;
  bool sent = code == 0 && sendPicture(name, out);
  /* And the frames of a play written beside it (<name>-000.png on). */
  for (int k = 0; sent && k < 1000; k++) {
    char frame[256], frameName[160];
    SDL_snprintf(frame, sizeof frame, SHOT_DIR "/%s-%03d.png", name, k);
    SDL_snprintf(frameName, sizeof frameName, "%s-%03d", name, k);
    if (sendPicture(frameName, frame)) remove(frame);
  }
  say("shot '%s': exit %d after %.1f ms, heap %.0f MB, picture %s%s%s", name, code,
      took, web3dHeapBytesJs() / 1048576.0, sent ? "sent" : "not sent",
      sent ? "" : "; last error: ", sent ? "" : SDL_GetError());
  return sent;
}

static void shotFrame(void) {
  if (s_done) return;
  const char *why = NULL;
  if (webGpuPageDeviceFailed(&why)) {
    say("no WebGPU device: %s", why);
    finish("no-device");
    return;
  }
  if (!webGpuPageDeviceReady()) {
    webGpuPageRequestDevice();
    return;
  }
  mkdir(SHOT_DIR, 0777);
  int failed = 0, index = 0;
  char *list = s_setting + 5;
  while (list != NULL && *list != '\0') {
    char *next = SDL_strchr(list, ';');
    if (next != NULL) *next++ = '\0';
    if (!runShot(list, index++)) failed++;
    list = next;
  }
  finish(failed == 0 ? "ok" : "some-failed");
}
#endif /* WINBOLO_WEB_GPU_TESTS */

/* ---- the game's view ----

   The player's switch (F3, or the key Key Setup gives the 3D view) turns
   the view on and off in a game, as often as wanted. It is drawn in the
   place of the classic view's squares, or, while the frame of the full
   screen map is up (Alt+Enter), in the map's place under the frame's
   panels (sdl3DrawFlushOverviewInWindow), and the switch leaves the frame
   as it is. The first time on, the
   WebGPU device is asked for and the view is prepared over the next frames
   (scene3d_prep.h) while the classic view stays up and playable, with the
   desktop's bar of how far it has got over it (web3d_imgui.cpp). The
   pipelines are the long part: the browser builds them in the background
   (WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_IN_BACKGROUND_BOOLEAN), so the
   page keeps its frame rate meanwhile. Once prepared, the view shows at
   once whenever it is switched on.

   Where the view cannot be had (no WebGPU in the browser, no adapter, the
   device refused or lost, a pipeline WebGPU will not build) the game goes
   on in the classic view, and the switch says why on the game's message
   line and the browser's console. The next press asks for the device and
   the view again, whatever stopped them. */

#define WEB3D_SLICE_NS 4000000u  /* the preparation's share of a frame */
#define WEB3D_FADE_MS 250        /* the bar's fade once the view is made */

static SDL_GPUDevice *s_device;
static Scene3dView *s_view;
static Scene3dSkinHost s_skin;
static OverviewSnapshot *s_snap;
static bool s_snapFilled;   /* the last web3dGameTake filled s_snap */

static bool s_want;         /* the switch has the 3D view on */
/* This game's server keeps the view from its players: the switch stays as
   the player left it and the view is not drawn until the next game. */
static bool s_refused;
static bool s_frameDrawn;   /* web3dGameFrame drew this frame (web3dFrameBegin) */
static bool s_failSaid;     /* a render that gave no picture was said, until one does */
static char s_failWhy[128]; /* SDL's error for the last render that gave none */
static bool s_showing;      /* the 3D picture is up */
static bool s_inGame;       /* a game frame since the last web3dFrame */
static bool s_inGameLast;   /* ... and before that one */
static bool s_switchPressed;
/* The straight down key was pressed (switchWatch), to be acted on in the
   next frame. */
static bool s_straightPressed;
static bool s_watching;     /* the switch's event watch is in */
/* A quality or ground the page's address asks for (?gpu3d=...:low, :medium,
   :high, :tiles), over the player's settings; -1 for none. */
static int s_qualityForced = -1;
static int s_tilesForced = -1;
/* Samples a pixel, at every quality: four (WebGPU has one or four). At one
   the view also makes the pipelines that only the Ultra quality draws with
   (distances as full floats, which WebGPU allows at one sample only), and
   their shader holds up the browser's whole page while it is built: in
   Edge, 22 s at a few frames a second, against 14 s at a full frame rate
   at four. ?gpu3d=game:msaa1 asks for one, for comparing. */
static int s_samples = 4;
static char s_why[256];     /* why the view cannot be had, or "" */
static bool s_lost;         /* the device was lost: the switch asks again */

/* The preparation. */
static Scene3dPrep s_prep;
static Scene3dGpuMaking *s_making;
static bool s_pipelinesAsked;   /* every pipeline handed to the browser */
static WebSdlGpuBackground s_bgBefore;
static int s_prepFile, s_prepFiles;
static bool s_prepSynced, s_imagesRead;
static double s_askedAt;        /* the press that wanted the view, ms */
static double s_prepBeganAt, s_pipelinesAskedAt, s_pipelinesMadeAt;
static int s_prepFrames;
static double s_prepLongest, s_prepLastFrame;
static double s_fadeFrom;       /* the bar's fade began, ms; 0 for none */
static int s_barStep;
static float s_barProgress;

/* The picture's place on the 2D canvas, in render coordinates, and its
   size in the 3D canvas's pixels, as last drawn. */
static SDL_FRect s_rect;
static int s_picW, s_picH;
static SDL_Renderer *s_renderer;

/* The camera the player moves: where it is between the chase position (0)
   and straight down (1), and its zoom. A game opens straight down, as the
   desktop's setting does unless changed. */
/* The camera's slide and zoom are the player's 3D View Slide and Zoom
   settings (gameFrontView3dSlide, gameFrontView3dZoom), saved a second
   after they stop changing, as on the desktop. */
static Uint64 s_camSaveAt;
static bool s_camOpened;  /* the camera put where a game opens, this game */
static int s_zoomSteps;          /* the wheel's notches since the last frame */
static bool s_zoomInWas, s_zoomOutWas, s_slideUpWas;
static Scene3dFreeCamRules s_rules;
static bool s_rulesMade;
/* The straight down key's camera (scene3d_overhead.h), as on the desktop:
   while it is on the camera has a slide and zoom of its own and the
   player's settings are left as they were. It belongs to this game. The
   web's camera has no pan and no look round, so there is no rig to keep. */
static Scene3dOverhead s_overhead;

/* The square under the pointer, and a click waiting to be sent. */
static int s_hoverX = -1, s_hoverY = -1;
static float s_lastMouseX = -1.0f, s_lastMouseY = -1.0f;
static bool s_clickWaiting;
static float s_clickX, s_clickY;    /* window coordinates */
static bool s_clickHeld;            /* its button-up is the view's too */
static SDL_EventFilter s_oldFilter;
static void *s_oldFilterData;
static bool s_filtering;

/* The player's own armour for the smoke from the tank: armour * 256 +
   full, plus 1; 0 until the game has said. */
static int s_ownArmour;
static bool s_alive, s_black;
/* Whether the game steers by free steering, where a tank's hull and aim
   agree, so Hull Follows Travel has nothing to separate. */
static bool s_freeSteering;
static Scene3dDeathHold s_deathHold;
static unsigned int s_tilesGen;
static bool s_haveTiles;
static char s_tankPicture[MAX_TANKS][3];

/* Frame times for the log. */
static double s_madeAt, s_frameMs, s_frameMost;
static int s_frames;
static double s_sinceSaid;
static Uint64 s_lastNs;

static double nowMs(void) { return emscripten_get_now(); }

/* The line id in the player's language, with reason (or NULL) as its
   {string1}, into out; the console has the reason whole where the line
   has room for less of it. */
static void sayWhy(char *out, size_t size, langid id, const char *reason) {
  MessageArgs args;
  SDL_zero(args);
  if (reason != NULL) SDL_strlcpy(args.string1, reason, sizeof args.string1);
  SDL_strlcpy(out, langGetTextFmt(id, &args), size);
  if (reason != NULL && SDL_strlen(reason) >= sizeof args.string1) {
    say("the reason in full: %s", reason);
  }
}

/* The game's message line, as the switch's answer. */
static void tellText(ClientSim *cs, const char *text) {
  say("%s", text);
  if (cs == NULL) return;
  clientMutexWaitFor();
  clientSimAssistantMessage(cs, langGetText(STR_VIEW3D_WEB_HEADING), text);
  clientMutexRelease();
}

static void tell(ClientSim *cs, langid id) {
  tellText(cs, langGetText(id));
}

/* The view's lines, its errors above all, on the console from now; every
   line of the GPU layer with ?gpu3d=game:debug. */
static void logLines(void) {
  bool all = s_setting != NULL && SDL_strstr(s_setting, "debug") != NULL;
  SDL_SetLogPriority(SDL_LOG_CATEGORY_RENDER, SDL_LOG_PRIORITY_WARN);
  SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, all ? SDL_LOG_PRIORITY_DEBUG : SDL_LOG_PRIORITY_WARN);
}

#if defined(WINBOLO_WEB_GPU_TESTS)
static void web3dReadQuality(const char *setting) {
  if (SDL_strstr(setting, "low") != NULL) s_qualityForced = SCENE3D_VIEW_QUALITY_LOW;
  if (SDL_strstr(setting, "medium") != NULL) s_qualityForced = SCENE3D_VIEW_QUALITY_MEDIUM;
  if (SDL_strstr(setting, "high") != NULL) s_qualityForced = SCENE3D_VIEW_QUALITY_HIGH;
  if (SDL_strstr(setting, "msaa1") != NULL) s_samples = 1;
  if (SDL_strstr(setting, "tiles") != NULL) s_tilesForced = 1;
  /* gputime: the GPU time of each render pass, kept in the page's
     globalThis.wbGpuTime (sdl_gpu_web_internal.h); nomirror: the float
     copies of depth textures left as they are, the picture then wrong. */
  bool timing = SDL_strstr(setting, "gputime") != NULL;
  if (timing) webGpuDeviceWantTimestamps();
  webSdlGpuTestTiming(timing, SDL_strstr(setting, "nomirror") != NULL);
}
#endif

/* The quality drawn: the player's (Settings, 3D Renderer), at most High,
   which is the most the web offers; Ultra and Custom, which a preferences
   document may hold, draw as High. */
static int qualityNow(void) {
  if (s_qualityForced >= 0) return s_qualityForced;
  int q = gameFrontView3dQuality;
  if (q < SCENE3D_VIEW_QUALITY_LOW) q = SCENE3D_VIEW_QUALITY_LOW;
  if (q > SCENE3D_VIEW_QUALITY_HIGH) q = SCENE3D_VIEW_QUALITY_HIGH;
  return q;
}

/* Whether the view is wanted, kept in the player's 3D View setting too
   (view3d_prefs.inc), so the next game opens as this one is left. Like the
   rest of the 3D settings it stays on this device: this browser keeps it
   between page loads (gamefront_wasm.c), and WinBolo.net never has it. */
static bool s_settingSeen;  /* the 3D View setting the view last followed */

static void setWant(bool on) {
  s_want = on;
  s_settingSeen = on;
  if ((bool)gameFrontView3d != on) {
    gameFrontView3d = on;
    gameFrontSaveCurrentPrefs();
  }
}

/* Whether the view is to be drawn: switched on, and not refused by this
   game's server. */
static bool viewWanted(void) {
  return s_want && !s_refused;
}

static void hidePicture(void) {
  if (s_showing) webGpuPageShowCanvas(false);
  s_showing = false;
}

/* Lets go of the view, the device's pipelines and the device. */
static void teardown(void) {
  hidePicture();
  if (s_making != NULL) {
    scene3dGpuMakingEnd(s_making);
    s_making = NULL;
  }
  if (s_view != NULL) {
    scene3dSkinHostRelease(&s_skin);
    scene3dViewDestroy(s_view);
    s_view = NULL;
  }
  scene3dSkinHostForget(&s_skin);
  if (s_device != NULL) {
    scene3dViewKeepDevice(s_device, false);
    SDL_DestroyGPUDevice(s_device);
    s_device = NULL;
  }
  if (scene3dPrepRunning(&s_prep)) scene3dPrepCancel(&s_prep);
  s_pipelinesAsked = false;
  s_haveTiles = false;
  s_fadeFrom = 0.0;
  s_lastNs = 0;
  SDL_memset(s_tankPicture, 0, sizeof s_tankPicture);
}

/* The view cannot be had: the classic view stays, and the reason (line id
   with reason as its {string1}) is kept for the switch to give. */
static void cannot(ClientSim *cs, langid id, const char *reason) {
  sayWhy(s_why, sizeof s_why, id, reason);
  bool wanted = s_want;
  /* The setting stays as the player left it, as on the desktop where the
     view cannot be drawn: this browser cannot, another may. */
  s_want = false;
  teardown();
  /* On the console always, for a report; on the message line when the
     player had asked for the view. */
  if (wanted) tellText(cs, s_why);
  else say("%s", s_why);
}

/* Whether the game's server keeps the overview from its players, as the
   desktop's 3D view asks (sdl3imgui.cpp): then the 3D view is not offered
   either. */
static bool serverRefuses(ClientSim *cs) {
  return cs != NULL && !clientSimIsSpectator(cs) &&
         (clientSimGetClassicMode(cs) ||
          clientSimGetOverviewWindow(cs) == (uint8_t)overviewWindowNone);
}

/* ---- the switch ---- */

static bool keyIs(int bound, SDL_Scancode fallback, SDL_Scancode code) {
  return (bound > 0 ? (SDL_Scancode)bound : fallback) == code;
}

/* Runs as SDL queues each event: notes a press of the switch or of the
   straight down key, unless a text field has the keyboard or Key Setup is
   learning a key. The press is acted on in the next frame. The straight
   down key is never taken with Alt or the Command key held. */
static bool SDLCALL switchWatch(void *data, SDL_Event *ev) {
  (void)data;
  if (ev->type != SDL_EVENT_KEY_DOWN || ev->key.repeat) return true;
  keyItems keys;
  windowGetKeys(&keys);
  bool view3d = keyIs(keys.kiView3d, SDL_SCANCODE_F3, ev->key.scancode);
  bool straight = keyIs(keys.kiView3dStraightDown, SDL_SCANCODE_F4, ev->key.scancode) &&
                  (ev->key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0;
  if (!view3d && !straight) return true;
  SDL_Window *window = sdl3DrawGetWindow();
  if (window != NULL && SDL_TextInputActive(window)) return true;
  if (imguiKeySetupIsCapturingInGameKey()) return true;
  if (view3d) s_switchPressed = true;
  else s_straightPressed = true;
  return true;
}

static void switchOn(ClientSim *cs) {
  if (serverRefuses(cs)) {
    tell(cs, STR_VIEW3D_WEB_SERVER_REFUSES);
    return;
  }
  if (s_lost || s_why[0] != '\0' || webGpuPageDeviceFailed(NULL)) {
    /* Lost, refused or failed before: the device and the view are asked
       for again, so a press always tries afresh. A browser with no WebGPU
       at all says so again at once. */
    say("the switch pressed after the 3D view failed (%s): asked for afresh",
        s_why[0] != '\0' ? s_why : "the device was lost");
    teardown();
    webGpuPageForgetDevice();
    s_lost = false;
    s_why[0] = '\0';
  }
  logLines();
  setWant(true);
  s_askedAt = nowMs();
  if (scene3dPrepRunning(&s_prep)) {
    scene3dPrepSetWanted(&s_prep, true);
    say("the switch pressed again while the view is prepared, at %.0f%%",
        (double)(scene3dPrepProgress(&s_prep) * 100.0f));
  } else {
    say("the switch pressed: the 3D view on%s", s_view != NULL ? "" : ", to be prepared");
  }
}

static void switchOff(void) {
  setWant(false);
  hidePicture();
  if (scene3dPrepRunning(&s_prep)) {
    /* The preparing goes on quietly, so the next press is instant. */
    scene3dPrepSetWanted(&s_prep, false);
  }
  say("the switch pressed: the classic view");
}

/* ---- the preparation ---- */

/* 1 in Firefox, by its user agent, for the console: the browser whose
   WebGPU builds pipelines on the thread its WebGL uses (deviceMade). */
EM_JS(int, web3dFirefoxJs, (void), {
  return navigator.userAgent.indexOf('Firefox/') >= 0 ? 1 : 0;
});

/* The player's words for why the page's WebGPU device failed. */
static langid pageFailedWhy(void) {
  switch (webGpuDeviceFailedKind()) {
  case WEBGPU_FAILED_NO_WEBGPU:   return STR_VIEW3D_WEB_WHY_NO_WEBGPU;
  case WEBGPU_FAILED_NO_INSTANCE: return STR_VIEW3D_WEB_WHY_NO_INSTANCE;
  case WEBGPU_FAILED_NO_ADAPTER:  return STR_VIEW3D_WEB_WHY_NO_ADAPTER;
  case WEBGPU_FAILED_REFUSED:     return STR_VIEW3D_WEB_WHY_REFUSED;
  case WEBGPU_FAILED_NO_CANVAS:   return STR_VIEW3D_WEB_WHY_NO_CANVAS;
  case WEBGPU_FAILED_LOST:        return STR_VIEW3D_WEB_WHY_LOST;
  default:                        return STR_VIEW3D_WEB_WHY_OTHER;
  }
}

/* The player's words for why SDL made no device on it. */
static langid deviceRefusedWhy(void) {
  switch (webSdlGpuDeviceRefused()) {
  case WEBSDL_REFUSED_NO_DEVICE:       return pageFailedWhy();
  case WEBSDL_REFUSED_NO_FLOAT_FILTER: return STR_VIEW3D_WEB_WHY_NO_FLOAT_FILTER;
  default:                             return STR_VIEW3D_WEB_WHY_OTHER;
  }
}

static bool deviceMade(ClientSim *cs) {
  if (s_device != NULL) return true;
  const char *why = NULL;
  if (webGpuPageDeviceFailed(&why)) {
    /* The browser's own words for the console; the player's in theirs. */
    say("no WebGPU device: %s", why);
    cannot(cs, STR_VIEW3D_WEB_UNAVAILABLE, langGetText(pageFailedWhy()));
    return false;
  }
  if (!webGpuPageDeviceReady()) {
    webGpuPageRequestDevice();
    return false;
  }
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_WGSL_BOOLEAN, true);
  SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
  SDL_SetBooleanProperty(props, WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_IN_BACKGROUND_BOOLEAN,
                         true);
  /* The pipelines one at a time. Firefox builds every pipeline, one after
     another, on the thread in its GPU process that the page's WebGL also
     waits on, so asked for together the page stops until the last is
     built; one at a time it carries on between them. Edge and Chrome build
     the first with the large shader once and the rest from it in a few
     milliseconds each, where together each builds it again side by side:
     one at a time is quicker there too. ?gpu3d=...:together asks for them
     all at once, for comparing. */
  bool oneAtATime = !(s_setting != NULL && SDL_strstr(s_setting, "together") != NULL);
  SDL_SetBooleanProperty(props, WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_ONE_AT_A_TIME_BOOLEAN,
                         oneAtATime);
  say("pipelines to be handed to the browser %s%s", oneAtATime ? "one at a time" : "together",
      web3dFirefoxJs() ? " (Firefox)" : "");
  s_device = SDL_CreateGPUDeviceWithProperties(props);
  SDL_DestroyProperties(props);
  if (s_device == NULL) {
    say("no SDL GPU device: %s", SDL_GetError());
    cannot(cs, STR_VIEW3D_WEB_UNAVAILABLE, langGetText(deviceRefusedWhy()));
    return false;
  }
  /* What the views share on the device stays between them. */
  scene3dViewKeepDevice(s_device, true);
  return true;
}

static void prepStart(void) {
  bool models = !scene3dSkinHostModelsHeld();
  bool pipelines = !scene3dGpuSharedMade(s_device, s_samples);
  scene3dPrepStart(&s_prep, SCENE3D_PREP_SHOW_BAR, pipelines, models);
  scene3dPrepSetWanted(&s_prep, viewWanted());
  s_pipelinesAsked = !pipelines;
  s_prepFile = s_prepFiles = 0;
  s_prepSynced = s_imagesRead = false;
  s_prepBeganAt = nowMs();
  s_prepFrames = 0;
  s_prepLongest = 0.0;
  s_prepLastFrame = 0.0;
  webSdlGpuBackgroundPipelines(&s_bgBefore);
  say("preparing the 3D view (pipelines %s, skin models %s), %.1f ms after the press",
      pipelines ? "to make in the background" : "made", models ? "to read" : "read",
      s_prepBeganAt - s_askedAt);
}

static bool viewMade(ClientSim *cs, SDL_Renderer *renderer) {
  if (s_view != NULL) return true;
  double began = nowMs();
  s_view = scene3dViewCreateSamples(s_device, renderer, s_samples);
  if (s_view == NULL) {
    cannot(cs, STR_VIEW3D_WEB_NOT_MADE, SDL_GetError());
    return false;
  }
  s_madeAt = nowMs();
  say("view made in %.1f ms", s_madeAt - began);
  s_skin.who = "web";
  scene3dSkinHostForget(&s_skin);
  return true;
}

/* The pipelines: every piece handed to the browser in the first frames,
   then their making in the background followed until the last has come. */
static void prepPipelines(ClientSim *cs, Uint64 began) {
  if (!s_pipelinesAsked) {
    if (s_making == NULL) s_making = scene3dGpuMakingBegin(s_device, s_samples);
    bool done = true;
    if (s_making != NULL) {
      done = scene3dGpuMakingStep(s_making, WEB3D_SLICE_NS - (SDL_GetTicksNS() - began));
      scene3dPrepSetWithin(&s_prep, 0.05f * scene3dGpuMakingDone(s_making));
      if (!done) return;
      bool made = scene3dGpuMakingEnd(s_making);
      s_making = NULL;
      if (!made) {
        cannot(cs, STR_VIEW3D_WEB_NO_SHADERS, SDL_GetError());
        return;
      }
    }
    s_pipelinesAsked = true;
    s_pipelinesAskedAt = nowMs();
    WebSdlGpuBackground b;
    webSdlGpuBackgroundPipelines(&b);
    say("%d pipelines handed to the browser in %.1f ms", b.asked - s_bgBefore.asked,
        s_pipelinesAskedAt - s_prepBeganAt);
    return;
  }
  WebSdlGpuBackground b;
  webSdlGpuBackgroundPipelines(&b);
  int asked = b.asked - s_bgBefore.asked;
  int come = (b.made - s_bgBefore.made) + (b.failed - s_bgBefore.failed);
  scene3dPrepSetWithin(&s_prep, asked > 0 ? 0.05f + 0.95f * (float)come / (float)asked : 1.0f);
  if (b.waiting > 0) return;
  s_pipelinesMadeAt = nowMs();
  say("%d pipelines made in the background: the last %.0f ms after the first was asked "
      "for, %d refused",
      asked, b.lastMadeMs - b.firstAskedMs, b.failed - s_bgBefore.failed);
  if (b.failed > s_bgBefore.failed) {
    cannot(cs, STR_VIEW3D_WEB_NO_PIPELINES, NULL);
    return;
  }
  if (viewMade(cs, s_renderer)) scene3dPrepNext(&s_prep);
}

/* A slice of the preparation, under the bar while the classic view is
   played. */
static void prepSlice(ClientSim *cs) {
  Uint64 began = SDL_GetTicksNS();
  double now = nowMs();
  if (s_prepLastFrame > 0.0) {
    double frame = now - s_prepLastFrame;
    s_prepFrames++;
    if (frame > s_prepLongest) s_prepLongest = frame;
  }
  s_prepLastFrame = now;
  switch (s_prep.step) {
  case SCENE3D_PREP_PIPELINES:
    prepPipelines(cs, began);
    break;
  case SCENE3D_PREP_MODELS:
    if (!viewMade(cs, s_renderer)) break;
    if (!s_prepSynced) {
      scene3dSkinHostSync(&s_skin, s_view, "web");
      s_prepSynced = true;
      s_prepFiles = scene3dViewSkinFiles(s_view);
      s_prepFile = 0;
      break;
    }
    while (s_prepFile < s_prepFiles && SDL_GetTicksNS() - began < WEB3D_SLICE_NS) {
      scene3dViewWarmSkinFile(s_view, s_prepFile++);
    }
    scene3dPrepSetWithin(&s_prep, s_prepFiles > 0 ? (float)s_prepFile / (float)s_prepFiles
                                                  : 1.0f);
    if (s_prepFile >= s_prepFiles) scene3dPrepNext(&s_prep);
    break;
  case SCENE3D_PREP_IMAGES:
    if (!viewMade(cs, s_renderer)) break;
    if (!s_prepSynced) {
      scene3dSkinHostSync(&s_skin, s_view, "web");
      s_prepSynced = true;
      break;
    }
    if (!s_imagesRead) {
      scene3dViewPrepareImages(s_view);
      s_imagesRead = true;
    }
    scene3dPrepSetWithin(&s_prep, 1.0f);
    scene3dPrepNext(&s_prep);
    break;
  case SCENE3D_PREP_GROUND:
    /* Not under the bar: the view's first frame builds its ground. */
    scene3dPrepNext(&s_prep);
    break;
  default:
    break;
  }
  if (s_view != NULL && !scene3dPrepRunning(&s_prep)) {
    say("prepared %.0f ms after it began; %d frames drawn meanwhile, the longest %.1f ms",
        nowMs() - s_prepBeganAt, s_prepFrames, s_prepLongest);
  }
}

/* ---- the view's settings, as the desktop sets them (sdl3draw.c) ---- */

static const Scene3dFreeCamRules *camRules(void) {
  if (!s_rulesMade) {
    scene3dFreeCamRulesInit(&s_rules);
    s_rules.turnPerPx = 0.0f;
    s_rules.keyPanPx = 0.0f;
    s_rules.mapSize = (float)MAP_ARRAY_SIZE;
    s_rules.windowSquares = (float)MAIN_SCREEN_SIZE_X;
    s_rulesMade = true;
  }
  return &s_rules;
}

static bool keyHeld(int scancode) {
  int n = 0;
  const bool *state = SDL_GetKeyboardState(&n);
  return scancode > 0 && scancode < n && state[scancode];
}

static bool keyPressed(int scancode, bool *was) {
  bool down = keyHeld(scancode);
  bool pressed = down && !*was;
  *was = down;
  return pressed;
}

/* The tilt keys (Page Up and Page Down unless Key Setup changes them), the
   wheel with the map's zoom modifier, and the map's zoom keys, as on the
   desktop. There is no change to the full screen map past the furthest
   zoom on the web. */
static void cameraInput(void) {
  keyItems keys;
  windowGetKeys(&keys);
  SDL_Window *window = sdl3DrawGetWindow();
  bool keysFree = !(window != NULL && SDL_TextInputActive(window)) &&
                  !imguiKeySetupIsCapturingInGameKey();
  int up = keys.kiView3dSlideUp > 0 ? keys.kiView3dSlideUp : SDL_SCANCODE_PAGEUP;
  int down = keys.kiView3dSlideDown > 0 ? keys.kiView3dSlideDown : SDL_SCANCODE_PAGEDOWN;
  Scene3dFreeCamInput in;
  SDL_zero(in);
  static Uint64 last;
  Uint64 now = SDL_GetTicksNS();
  in.dt = last == 0 ? 0.0f : (float)(now - last) / 1.0e9f;
  if (in.dt > 0.25f) in.dt = 0.25f;
  last = now;
  bool zoomIn = keyPressed(keys.kiOverviewZoomIn, &s_zoomInWas);
  bool zoomOut = keyPressed(keys.kiOverviewZoomOut, &s_zoomOutWas);
  bool slideUp = keyPressed(up, &s_slideUpWas);
  if (keysFree) {
    if (keyHeld(up)) in.tiltKeys += 1.0f;
    if (keyHeld(down)) in.tiltKeys -= 1.0f;
    if (zoomIn) s_zoomSteps++;
    if (zoomOut) s_zoomSteps--;
    in.tiltUpPress = slideUp;
  }
  in.zoomSteps = s_zoomSteps;
  s_zoomSteps = 0;
  if (!s_camOpened) {
    /* The first 3D frame of a game: the camera goes where the setting
       says a game opens, and stays the player's to move after that. */
    s_camOpened = true;
    if (gameFrontView3dOpen == VIEW3D_OPEN_CHASE) {
      gameFrontView3dSlide = 0.0f;
    } else if (gameFrontView3dOpen == VIEW3D_OPEN_TOP_DOWN) {
      gameFrontView3dSlide = 1.0f;
    }
  }
  /* The player's own slide and zoom, or the straight down key's camera's
     while it is on, which are never saved. */
  Scene3dFreeCam cam;
  SDL_zero(cam);
  scene3dOverheadHands(&s_overhead, gameFrontView3dSlide, gameFrontView3dZoom, &cam.slide,
                       &cam.zoom);
  const float slideWas = cam.slide, zoomWas = cam.zoom;
  (void)scene3dFreeCamApply(&cam, camRules(), &in);
  Uint64 nowMsTicks = SDL_GetTicks();
  if (cam.slide != slideWas || cam.zoom != zoomWas) {
    if (scene3dOverheadTakeHands(&s_overhead, cam.slide, cam.zoom)) {
      gameFrontView3dSlide = cam.slide;
      gameFrontView3dZoom = cam.zoom;
      s_camSaveAt = nowMsTicks + 1000;
    }
  } else if (s_camSaveAt != 0 && nowMsTicks >= s_camSaveAt) {
    s_camSaveAt = 0;
    gameFrontSaveCurrentPrefs();
  }
  scene3dOverheadStep(&s_overhead, gameFrontView3dSlide, gameFrontView3dZoom, in.dt);
}

/* The tile sheet the classic view draws from, for the ground's tiles,
   built again whenever the skin's tiles change (scene3dSyncTiles). */
static void syncTiles(void) {
  scene3dSkinHostSync(&s_skin, s_view, "web");
  unsigned int gen = sdl3DrawGetTilesGeneration();
  if (s_haveTiles && s_tilesGen == gen) return;
  s_haveTiles = true;
  s_tilesGen = gen;
  int scale = sdl3DrawGetSheetScale();
  if (scale < 1) scale = 1;
  if (scale > 4) scale = 4;
  SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * scale);
  if (sheet == NULL) return;
  SDL_Surface *rgba = SDL_ConvertSurface(sheet, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(sheet);
  if (rgba == NULL) return;
  uint8_t *pixels = SDL_malloc((size_t)rgba->w * (size_t)rgba->h * 4);
  if (pixels != NULL) {
    for (int y = 0; y < rgba->h; y++) {
      SDL_memcpy(pixels + (size_t)y * (size_t)rgba->w * 4,
                 (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
                 (size_t)rgba->w * 4);
    }
    mapViewInit();
    scene3dViewSetTileSheet(s_view, pixels, rgba->w, rgba->h, mapViewPosX, mapViewPosY, scale);
    SDL_free(pixels);
  }
  SDL_DestroySurface(rgba);
}

/* The flag or bot chip each tank flies, as the desktop gives them
   (scene3dFeedTankPictures). */
static void feedTankPictures(void) {
  static uint8_t picture[SCENE3D_TANK_PICTURE_W * SCENE3D_TANK_PICTURE_H * 4];
  static uint8_t drawn[SCENE3D_TANK_PICTURE_W * SCENE3D_TANK_PICTURE_H * 4];
  static const uint8_t backing[3] = {SCENE3D_PAL_TANK_FLAG_BACKING};
  for (int i = 0; i < MAX_TANKS; i++) {
    char want[3] = "";
    if (!gameFrontView3dTankFlags) {
      /* The setting is off: every tank flies its pennant. */
    } else if (sdl3ImguiPlayerIsBot((unsigned char)i)) {
      want[0] = sdl3ImguiPlayerIsAlly((unsigned char)i) ? '+' : '-';
    } else {
      sdl3ImguiPlayerCountry((unsigned char)i, want);
    }
    if (SDL_strcmp(want, s_tankPicture[i]) == 0) continue;
    SDL_memcpy(s_tankPicture[i], want, sizeof want);
    bool made = false;
    if (want[0] == '+' || want[0] == '-') {
      SDL_Surface *chip = sdl3ImguiCreateBotIconSurface(want[0] == '+', SCENE3D_TANK_PICTURE_H);
      made = chip != NULL && chip->format == SDL_PIXELFORMAT_RGBA32 &&
             scene3dTankPictureCompose((const uint8_t *)chip->pixels, chip->w, chip->h,
                                       chip->pitch, backing, picture);
      SDL_DestroySurface(chip);
    } else if (want[0] != '\0') {
      made = flagsRasterize(want, SCENE3D_TANK_PICTURE_W, SCENE3D_TANK_PICTURE_H, drawn) &&
             scene3dTankPictureCompose(drawn, SCENE3D_TANK_PICTURE_W, SCENE3D_TANK_PICTURE_H,
                                       SCENE3D_TANK_PICTURE_W * 4, backing, picture);
    }
    scene3dViewSetTankPicture(s_view, i, made ? picture : NULL);
  }
}

static void applySettings(void) {
  extern bool labelSelf;
  extern bool showPillLabels;
  extern bool showBaseLabels;
  /* The player's settings (Settings, 3D Renderer), applied as the desktop
     applies them (sdl3draw.c) each frame. */
  {
    float slide = 0.0f, zoom = 1.0f;
    scene3dOverheadShown(&s_overhead, gameFrontView3dSlide, gameFrontView3dZoom, &slide, &zoom);
    scene3dViewSetSlide(s_view, slide);
    scene3dViewSetZoom(s_view, zoom);
  }
  scene3dViewSetMarkedPlayer(s_view, SCENE3D_VIEW_MARK_NONE);
  scene3dViewSetLabelSelf(s_view, labelSelf);
  scene3dViewSetNumberLabels(s_view, showPillLabels, showBaseLabels);
  scene3dViewSetGroundTiles(s_view, s_tilesForced > 0 || gameFrontView3dTiles);
  /* The level's values, with the player's own tank motion and camera shake
     at every level. */
  scene3dViewSetQuality(s_view, qualityNow());
  const Scene3dDetail *level = scene3dViewDetail(s_view);
  if (level != NULL) {
    Scene3dDetail detail = *level;
    detail.motion = gameFrontView3dTankMotion ? 1 : 0;
    detail.shake = gameFrontView3dShake ? 1 : 0;
    scene3dViewSetDetail(s_view, &detail);
  }
  scene3dViewSetWind(s_view, gameFrontView3dWind);
  /* Hull Follows Travel: a tank travels along its sixteenth of a turn, but
     along its exact facing under free steering, where hull and aim agree. */
  scene3dViewSetHullFollows(s_view, gameFrontView3dHullFollows && !s_freeSteering);
  scene3dViewSetBaseBeams(s_view, gameFrontView3dHudBaseBeams);
  /* The skin's Grid=On or Off overrules the player's setting. */
  scene3dViewSetGrid(s_view, scene3dViewSkinGrid(s_view, gameFrontView3dGrid));
  scene3dViewSetGunsightShown(s_view, true);
  scene3dViewSetShake(s_view, gameFrontView3dShake);
  scene3dViewSetCameraTopDown(s_view,
                              scene3dOverheadStraightDown(&s_overhead, gameFrontView3dTopDown));
  scene3dViewSetCameraTopPitch(s_view, gameFrontView3dTopAngle);
  scene3dViewSetCameraTurnTime(s_view, gameFrontView3dTurnTime);
  scene3dViewSetCameraHeadingMode(s_view, gameFrontView3dCamHeading);
  scene3dViewSetClouds(s_view, gameFrontView3dClouds);
  scene3dViewSetCloudsOverhead(s_view, gameFrontView3dCloudsOverhead);
  Scene3dViewBlurs blurs;
  SDL_zero(blurs);
  blurs.sightDim = (float)gameFrontView3dSightDim / 100.0f;
  blurs.sightBlur = (float)gameFrontView3dSightBlur / 100.0f;
  blurs.sightLine = gameFrontView3dSightLine;
  blurs.focusBlur = (uint32_t)gameFrontView3dFocusBlur;
  blurs.focusStrength = (float)gameFrontView3dFocusStrength / 100.0f;
  scene3dViewSetBlurs(s_view, &blurs);
  /* The player's own tank's damage alone (scene3dFeedDamage). */
  float damage[MAX_TANKS];
  int own = s_ownArmour - 1;
  int me = -1;
  if (own >= 0 && overviewSnapshotTankAlive(s_snap)) me = overviewSnapshotMyPlayerNum(s_snap);
  scene3dDamageOwnTank(damage, me, own >> 8, own & 0xFF);
  scene3dViewSetPlayerDamage(s_view, damage, MAX_TANKS);
  scene3dViewSetHurtSmoke(s_view, gameFrontView3dTankSmoke);
  /* The dead bases someone holds, whose flags are lowered. */
  uint8_t squares[MAX_BASES][2];
  int n = 0;
  int count = overviewSnapshotItemLabelCount(s_snap);
  const OverviewItemLabel *labels = overviewSnapshotItemLabels(s_snap);
  for (int i = 0; labels != NULL && i < count && n < MAX_BASES; i++) {
    if (!labels[i].isBase || !labels[i].dead) continue;
    squares[n][0] = labels[i].mapX;
    squares[n][1] = labels[i].mapY;
    n++;
  }
  scene3dViewSetDeadBases(s_view, (const uint8_t(*)[2])squares, n);
  feedTankPictures();
  scene3dViewSetHoverSquare(s_view, s_hoverX, s_hoverY);
  scene3dViewSetPaused(s_view, clientFrontAnyPause());
}

/* ---- the pointer over the picture ---- */

/* Window coordinates to the last picture's pixels; false off it. */
static bool toPicture(float wx, float wy, float *px, float *py) {
  if (s_renderer == NULL || s_picW <= 0 || s_rect.w <= 0.0f || s_rect.h <= 0.0f) return false;
  float rx = 0.0f, ry = 0.0f;
  if (!SDL_RenderCoordinatesFromWindow(s_renderer, wx, wy, &rx, &ry)) return false;
  if (rx < s_rect.x || ry < s_rect.y || rx >= s_rect.x + s_rect.w || ry >= s_rect.y + s_rect.h) {
    return false;
  }
  *px = (rx - s_rect.x) * (float)s_picW / s_rect.w;
  *py = (ry - s_rect.y) * (float)s_picH / s_rect.h;
  return true;
}

/* Runs as SDL queues each event, while the picture is up: a left press on
   it that no window of the interface takes is the view's, as a click on
   the desktop's 3D view is, and is kept from the classic view's own
   handling (which would build on the classic square under the pointer). */
static bool SDLCALL clickFilter(void *data, SDL_Event *ev) {
  (void)data;
  if (s_showing && s_view != NULL && !web3dImguiWantsMouse()) {
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev->button.button == SDL_BUTTON_LEFT &&
        ev->button.which != SDL_TOUCH_MOUSEID) {
      float px, py;
      if (toPicture(ev->button.x, ev->button.y, &px, &py)) {
        s_clickWaiting = true;
        s_clickX = ev->button.x;
        s_clickY = ev->button.y;
        s_clickHeld = true;
        return false;
      }
    }
  }
  if (ev->type == SDL_EVENT_MOUSE_BUTTON_UP && ev->button.button == SDL_BUTTON_LEFT &&
      s_clickHeld) {
    s_clickHeld = false;
    return false;
  }
  return s_oldFilter != NULL ? s_oldFilter(s_oldFilterData, ev) : true;
}

static void filterOn(bool on) {
  if (on == s_filtering) return;
  if (on) {
    s_oldFilter = NULL;
    s_oldFilterData = NULL;
    SDL_GetEventFilter(&s_oldFilter, &s_oldFilterData);
    SDL_SetEventFilter(clickFilter, NULL);
  } else {
    SDL_SetEventFilter(s_oldFilter, s_oldFilterData);
    s_oldFilter = NULL;
    s_oldFilterData = NULL;
  }
  s_filtering = on;
}

/* The square under the pointer from the last picture, read afresh each
   frame as the desktop does where the pointer cannot be carried; moving
   the pointer over the picture moves the build cursor there, and a click
   sends the builder there with the build action chosen. */
static void pointer(ClientSim *cs) {
  float mx = 0.0f, my = 0.0f, px = 0.0f, py = 0.0f;
  SDL_GetMouseState(&mx, &my);
  bool moved = mx != s_lastMouseX || my != s_lastMouseY;
  s_lastMouseX = mx;
  s_lastMouseY = my;
  bool waiting = cs == NULL || !s_alive;
  int x = -1, y = -1;
  bool picked = !waiting && !web3dImguiWantsMouse() && toPicture(mx, my, &px, &py) &&
                scene3dViewPickSquare(s_view, px, py, &x, &y);
  s_hoverX = picked ? x : -1;
  s_hoverY = picked ? y : -1;
  if (picked && moved) buildCursorSetTile((BYTE)x, (BYTE)y);
  if (s_clickWaiting) {
    s_clickWaiting = false;
    int cx = -1, cy = -1;
    if (!waiting && toPicture(s_clickX, s_clickY, &px, &py) &&
        scene3dViewPickSquare(s_view, px, py, &cx, &cy)) {
      clientMutexWaitFor();
      clientSimManMoveToMap(cs, (BYTE)cx, (BYTE)cy, clientSimGetCurrentBuildSelect(cs));
      clientMutexRelease();
      buildCursorSetTile((BYTE)cx, (BYTE)cy);
      say("click: builder sent to %d,%d", cx, cy);
    }
  }
}

bool web3dWheelOnPicture(void) {
  if (!s_showing || s_view == NULL) return false;
  float mx = 0.0f, my = 0.0f, px, py;
  SDL_GetMouseState(&mx, &my);
  return toPicture(mx, my, &px, &py) && !web3dImguiWantsMouse();
}

bool web3dWheel(double deltaY) {
  if (deltaY == 0.0 || !web3dWheelOnPicture()) return false;
  /* As on the desktop: the wheel zooms the camera with the map's zoom key
     held (Left Ctrl unless Key Setup changes it), or always where that key
     is none; otherwise it is the gunsight's. */
  keyItems keys;
  windowGetKeys(&keys);
  int sc = keys.kiOverviewZoom;
  bool zooms = sc <= 0;
  if (!zooms && sc < SDL_SCANCODE_COUNT) {
    SDL_Keymod mask = SDL_KMOD_NONE;
    switch (sc) {
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: mask = SDL_KMOD_CTRL; break;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: mask = SDL_KMOD_SHIFT; break;
    case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: mask = SDL_KMOD_ALT; break;
    case SDL_SCANCODE_LGUI: case SDL_SCANCODE_RGUI: mask = SDL_KMOD_GUI; break;
    default: break;
    }
    zooms = mask != SDL_KMOD_NONE ? (SDL_GetModState() & mask) != 0 : keyHeld(sc);
  }
  if (!zooms) return false;
  s_zoomSteps += deltaY < 0.0 ? 1 : -1;
  say("the wheel zooms the camera %s", deltaY < 0.0 ? "in" : "out");
  return true;
}

/* ---- each frame ---- */

void web3dGameTake(ClientSim *cs) {
  if (s_mode == MODE_UNREAD) readSetting();
  if (s_mode == MODE_SHOT || cs == NULL) return;
  s_inGame = true;
  s_snapFilled = false;
  /* Taken only while the view is drawn or prepared: with it off, a game
     frame costs the classic view alone. */
  if (!viewWanted() && !scene3dPrepRunning(&s_prep)) return;
  if (s_snap == NULL) s_snap = overviewSnapshotCreate();
  if (s_snap == NULL) return;
  clientSimFillOverviewSnapshot(cs, s_snap);
  /* The player's own death, held while the 3D view shows it going
     (scene3dTakeDeath), read under the same lock. */
  bool black = overviewSnapshotBlackout(s_snap);
  bool sank = black && !s_deathHold.wasBlack && s_showing && scene3dViewSelfSank(s_view);
  scene3dDeathHoldStep(&s_deathHold, black, black ? clientSimGetMyTankLastDeath(cs) : 0, sank,
                       black ? clientSimGetMyTankDeathWait(cs) : 0, GAME_NUMGAMETICKS_SEC);
  /* The player's own armour for the smoke from a hurt tank, and whether
     the tank is there to send the builder from. */
  BYTE shells, mines, armour, trees, fullShells, fullMines, fullArmour, fullTrees;
  clientSimGetTankStats(cs, &shells, &mines, &armour, &trees);
  clientSimGetTankFullStats(cs, &fullShells, &fullMines, &fullArmour, &fullTrees);
  s_ownArmour = ((int)armour << 8 | (int)fullArmour) + 1;
  s_alive = clientSimIsMyTankAlive(cs);
  s_freeSteering = clientSimGetFreeSteering(cs);
  s_black = black;
  s_snapFilled = true;
}

static void gameSay(double ms) {
  s_frames++;
  s_frameMs += ms;
  if (ms > s_frameMost) s_frameMost = ms;
  double now = nowMs();
  if (now - s_sinceSaid >= 5000.0) {
    say("game frames: %d, %.2f ms each on the page's thread for the view, most "
        "%.2f ms, heap %.0f MB",
        s_frames, s_frameMs / s_frames, s_frameMost, web3dHeapBytesJs() / 1048576.0);
    s_frames = 0;
    s_frameMs = s_frameMost = 0.0;
    s_sinceSaid = now;
  }
}

/* The picture is not shown this frame after all: the canvas under the 2D
   one is hidden, and the full screen map is drawn in its place from the
   next frame (web3dPictureUp). */
static void noPicture(void) {
  hidePicture();
}

void web3dFrameBegin(void) {
  s_frameDrawn = false;
}

void web3dNewGame(void) {
  /* As the desktop's view is for each game (sdl3DrawNewGame): its meshes
     of the last game's ground go, and its copy of the game with them. */
  scene3dViewReset(s_view);
  overviewSnapshotDestroy(s_snap);
  s_snap = NULL;
  s_snapFilled = false;
  /* And what it held of the player's tank and the last server. */
  SDL_zero(s_deathHold);
  s_ownArmour = 0;
  s_refused = false;
  s_camOpened = false;
  scene3dOverheadInit(&s_overhead);
  s_hoverX = s_hoverY = -1;
  s_clickWaiting = false;
}

void web3dGameFrame(SDL_Renderer *renderer, const SDL_FRect *rect) {
  if (s_mode == MODE_SHOT || renderer == NULL || rect == NULL || !s_snapFilled) return;
  /* Once a frame, wherever it is asked for from. */
  if (s_frameDrawn) return;
  s_frameDrawn = true;
  ClientSim *cs = humanSim;
  s_renderer = renderer;
  s_rect = *rect;
  bool preparing = scene3dPrepRunning(&s_prep);
  if (!viewWanted() && !preparing) return;
  if (viewWanted() && serverRefuses(cs)) {
    /* This server's game alone: the switch and the setting are kept for
       the next game (web3dNewGame). */
    s_refused = true;
    hidePicture();
    if (scene3dPrepRunning(&s_prep)) scene3dPrepSetWanted(&s_prep, false);
    tell(cs, STR_VIEW3D_WEB_SERVER_REFUSES);
    return;
  }
  if (!deviceMade(cs)) return;
  if (s_view == NULL && !preparing) {
    prepStart();
    preparing = true;
  }
  if (preparing) {
    prepSlice(cs);
    if (scene3dPrepRunning(&s_prep) || s_view == NULL) return;
    if (s_prep.wanted) s_fadeFrom = nowMs();
  }
  if (!viewWanted() || s_view == NULL) return;

  double began = nowMs();
  int outW = 0, outH = 0;
  SDL_GetCurrentRenderOutputSize(renderer, &outW, &outH);
  webGpuPageMakeCanvas();
  int cw = 0, ch = 0;
  if (!webGpuPageFitCanvas(&cw, &ch) || outW <= 0 || outH <= 0) {
    noPicture();
    return;
  }
  /* The picture at the canvas's own pixels for the place it fills. */
  int w = (int)(rect->w * (float)cw / (float)outW + 0.5f);
  int h = (int)(rect->h * (float)ch / (float)outH + 0.5f);
  if (w < 16 || h < 16) {
    noPicture();
    return;
  }
  /* Under the black of the player's own death the classic view's black
     shows, as the 2D canvas is left as drawn. */
  if (scene3dDeathHoldBlack(&s_deathHold, s_black) &&
      !(s_deathHold.shown || s_deathHold.fading)) {
    hidePicture();
    return;
  }
  cameraInput();
  pointer(cs);
  syncTiles();
  applySettings();
  Uint64 now = SDL_GetTicksNS();
  float dt = s_lastNs == 0 ? 0.0f : (float)(now - s_lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_lastNs = now;
  SDL_Texture *tex = scene3dViewRender(s_view, s_snap, s_deathHold.shown || s_deathHold.fading,
                                       w, h, dt);
  SDL_GPUTexture *picture =
      tex != NULL ? SDL_GetPointerProperty(SDL_GetTextureProperties(tex),
                                           WEBSDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL)
                  : NULL;
  if (picture == NULL) {
    const char *err = SDL_GetError();
    if (scene3dViewLost(s_view)) {
      /* Frames have failed for long enough that the view takes its device
         as lost (one failed frame is not enough) and draws no more: the
         classic view, the reason told, and the next press asks the browser
         again, as for a device the browser says it lost. The console has
         this frame's error, else the last failed frame's. */
      say("the 3D view's device looks lost: frames could not be handed to it (%s)",
          err[0] != '\0' ? err : s_failWhy[0] != '\0' ? s_failWhy : "no error given");
      cannot(cs, STR_VIEW3D_WEB_DEVICE_LOST, langGetText(STR_VIEW3D_WEB_LOST_FRAMES));
      s_lost = true;
      s_failSaid = false;
      s_failWhy[0] = '\0';
      return;
    }
    SDL_strlcpy(s_failWhy, err, sizeof s_failWhy);
    /* Said once for each run of frames without a picture. */
    if (!s_failSaid) say("no picture this frame: %s", s_failWhy);
    s_failSaid = true;
    noPicture();
    return;
  }
  s_failSaid = false;
  s_failWhy[0] = '\0';
  s_picW = w;
  s_picH = h;
  /* The classic view's squares come out of the 2D canvas, so the picture
     under them shows through; the panels and windows drawn next go over. */
  SDL_BlendMode mode = SDL_BLENDMODE_NONE;
  Uint8 r = 0, g = 0, b = 0, a = 0;
  SDL_GetRenderDrawBlendMode(renderer, &mode);
  SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
  SDL_RenderFillRect(renderer, rect);
  SDL_SetRenderDrawColor(renderer, r, g, b, a);
  SDL_SetRenderDrawBlendMode(renderer, mode);
  if (!s_showing) webGpuPageShowCanvas(true);
  if (!webGpuPageShowTextureIn(s_device, picture, rect, outW, outH)) {
    /* The canvas was put up for a first picture above. */
    if (!s_showing) webGpuPageShowCanvas(false);
    noPicture();
    return;
  }
#if defined(WINBOLO_WEB_GPU_TESTS)
  webSdlGpuTimeFrame(s_device);
#endif
  if (!s_showing) {
    s_showing = true;
    say("game picture shown %dx%d, %.1f ms after the press, %.1f ms after the view was made",
        w, h, nowMs() - s_askedAt, nowMs() - s_madeAt);
  }
  gameSay(nowMs() - began);
}

/* ---- for the interface's frame (web3d_imgui.cpp) ---- */

bool web3dBar(float *alpha, int *step, float *progress, SDL_FRect *place) {
  *alpha = 1.0f;
  if (scene3dPrepRunning(&s_prep)) {
    if (scene3dPrepShowNow(&s_prep) == SCENE3D_PREP_SHOW_NONE || !s_inGameLast) return false;
    s_barStep = s_prep.step;
    s_barProgress = scene3dPrepProgress(&s_prep);
  } else {
    if (s_fadeFrom <= 0.0) return false;
    double gone = nowMs() - s_fadeFrom;
    if (gone >= WEB3D_FADE_MS || !s_inGameLast) {
      s_fadeFrom = 0.0;
      return false;
    }
    s_barProgress = 1.0f;
    *alpha = 1.0f - (float)(gone / WEB3D_FADE_MS);
  }
  *step = s_barStep;
  *progress = s_barProgress;
  *place = s_rect;
  return true;
}

Scene3dView *web3dOverlayView(SDL_FRect *place, float *perPixelX, float *perPixelY,
                              bool *hover) {
  if (!s_showing || s_view == NULL || s_picW <= 0 || s_picH <= 0) return NULL;
  *place = s_rect;
  *perPixelX = s_rect.w / (float)s_picW;
  *perPixelY = s_rect.h / (float)s_picH;
  *hover = s_hoverX >= 0;
  return s_view;
}

bool web3dCannotDraw(void) {
  /* A device lost while drawing is not counted: the next press asks the
     browser again. */
  return s_why[0] != '\0' && !s_lost;
}

ClientSim *web3dOverlaySim(void) {
  return humanSim;
}

/* ---- the page's frame ---- */

bool web3dShowing(void) {
  if (s_mode == MODE_UNREAD) readSetting();
  if (s_mode == MODE_SHOT) return false;
  return viewWanted() || scene3dPrepRunning(&s_prep);
}

bool web3dPictureCovers(float wx, float wy) {
  float px, py;
  return web3dPictureUp() && toPicture(wx, wy, &px, &py);
}

bool web3dPictureUp(void) {
  return s_showing && s_view != NULL;
}

void web3dFrame(void) {
  if (s_mode == MODE_UNREAD) readSetting();
#if defined(WINBOLO_WEB_GPU_TESTS)
  if (s_mode == MODE_SHOT) {
    shotFrame();
    return;
  }
#endif
  if (!s_watching) {
    SDL_AddEventWatch(switchWatch, NULL);
    s_watching = true;
    if (s_mode == MODE_GAME) {
      /* ?gpu3d=game: the switch on from the first game. */
      s_switchPressed = false;
      s_want = true;
      s_askedAt = nowMs();
      logLines();
    }
  }
  web3dImguiFrame();
  ClientSim *cs = humanSim;
  /* The 3D View setting changed by other than the switch: read from the
     preferences at the page's start, or ticked in Settings. In a game it
     acts as a press would; out of one the view is wanted, and prepared
     over the classic view, from the next game's first frame. */
  if ((bool)gameFrontView3d != s_settingSeen) {
    s_settingSeen = (bool)gameFrontView3d;
    if (s_settingSeen != s_want) {
      if (!s_settingSeen) {
        switchOff();
      } else if (s_inGame || s_inGameLast) {
        switchOn(cs);
      } else {
        s_want = true;
        s_askedAt = nowMs();
      }
    }
  }
  /* A press of the switch acts in a game only. */
  if (s_switchPressed) {
    s_switchPressed = false;
    if (s_refused && (s_inGame || s_inGameLast)) {
      /* Refused by this game's server: the switch stays as it is. */
      tell(cs, STR_VIEW3D_WEB_SERVER_REFUSES);
    } else if (s_inGame || s_inGameLast) {
      if (s_want) switchOff();
      else switchOn(cs);
    }
  }
  /* The straight down key acts in a game only. In the classic view it puts
     the 3D view on as the switch does, and the view comes up looking
     straight down; in the 3D view it goes on and off, easing either way
     once the picture is up. */
  if (s_straightPressed) {
    s_straightPressed = false;
    if (s_refused && (s_inGame || s_inGameLast)) {
      tell(cs, STR_VIEW3D_WEB_SERVER_REFUSES);
    } else if (s_inGame || s_inGameLast) {
      if (!s_want) {
        switchOn(cs);
        if (s_want) {
          scene3dOverheadOn(&s_overhead, gameFrontView3dSlide, gameFrontView3dZoom, NULL,
                            false);
        }
      } else if (s_overhead.on) {
        scene3dOverheadOff(&s_overhead, gameFrontView3dSlide, gameFrontView3dZoom,
                           gameFrontView3dTopDown, NULL, s_showing);
      } else {
        scene3dOverheadOn(&s_overhead, gameFrontView3dSlide, gameFrontView3dZoom, NULL,
                          s_showing);
      }
    }
  }
  /* The view off, however it went, ends the straight down key's camera. */
  if (!s_want && s_overhead.on) {
    scene3dOverheadOff(&s_overhead, gameFrontView3dSlide, gameFrontView3dZoom,
                       gameFrontView3dTopDown, NULL, false);
  }
  /* A device lost while the view had it: the classic view, and the next
     press asks the browser again. */
  if (s_device != NULL && webGpuPageDeviceFailed(NULL)) {
    const char *why = NULL;
    webGpuPageDeviceFailed(&why);
    bool wanted = s_want;
    say("the WebGPU device was lost: %s", why);
    sayWhy(s_why, sizeof s_why, STR_VIEW3D_WEB_DEVICE_LOST,
           langGetText(STR_VIEW3D_WEB_LOST_BROWSER));
    s_want = false;
    teardown();
    s_lost = true;
    if (wanted || s_showing) tellText(cs, s_why);
    else say("%s", s_why);
  }
  /* Out of the game (the menu, the lobby) the picture goes, and comes
     back with the next game frame. */
  if (s_showing && !s_inGame) hidePicture();
  if (!s_inGame) s_camOpened = false;
  /* Out of the game for a second frame, the straight down key's camera
     goes with it; the next game starts with it off (web3dNewGame too). */
  if (!s_inGame && !s_inGameLast) scene3dOverheadInit(&s_overhead);
  filterOn(s_showing);
  s_inGameLast = s_inGame;
  s_inGame = false;
}
