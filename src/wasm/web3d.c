/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          web3d
 * Filename:      web3d.c
 * Purpose:
 *   The 3D view in the web client, for a page opened with
 *   ?gpu3d=<what>:
 *     shot:<name>=<args>;<name>=<args>...
 *                   draws each picture with the desktop's
 *                   Scene3dShot (src/tools/scene3d_shot.c,
 *                   compiled in with its main renamed), its
 *                   arguments separated by commas (a comma
 *                   inside one written as '~'), and sends
 *                   the PNG it wrote to the test server
 *                   (/__gpu3d/shot?name=), one by one
 *     game         draws the game's view in 3D at Low in place
 *                   of the classic view's squares, on the
 *                   page's WebGPU canvas under the 2D canvas,
 *                   once a WebGPU device has come; the classic
 *                   view shows until then, and for good if
 *                   none comes
 *   Lines go to the console and to /__gpu3d/log; the end to
 *   /__gpu3d/done. The device is the page's WebGPU device
 *   through SDL's GPU functions (sdl_gpu_web.h).
 *********************************************************/

#include "web3d.h"

#include <SDL3/SDL.h>
#include <emscripten.h>
#include <stdio.h>
#include <sys/stat.h>

#include "../bolo/public/client_sim.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
#include "../gui/sdl3/scene3d_skin_host.h"
#include "webgpu_page.h"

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

EM_JS(double, web3dHeapBytesJs, (void), { return HEAP8.length; });

typedef enum { MODE_UNREAD, MODE_OFF, MODE_SHOT, MODE_GAME } Mode;

static Mode s_mode = MODE_UNREAD;
static char *s_setting;
static bool s_done;

static void say(const char *fmt, ...) {
  char line[1024];
  va_list ap;
  va_start(ap, fmt);
  SDL_vsnprintf(line, sizeof line - 1, fmt, ap);
  va_end(ap);
  printf("[gpu3d] %s\n", line);
  SDL_strlcat(line, "\n", sizeof line);
  web3dPostJs("/__gpu3d/log", line, (int)SDL_strlen(line));
}

static void finish(const char *how) {
  char body[256];
  s_done = true;
  SDL_snprintf(body, sizeof body, "{\"result\": \"%s\"}", how);
  say("done: %s", how);
  web3dPostJs("/__gpu3d/done", body, (int)SDL_strlen(body));
}

static void readSetting(void) {
  int n = web3dSettingJs(NULL, 0);
  s_mode = MODE_OFF;
  if (n <= 0) return;
  s_setting = SDL_malloc((size_t)n + 1);
  if (s_setting == NULL) return;
  web3dSettingJs(s_setting, n + 1);
  if (SDL_strncmp(s_setting, "shot:", 5) == 0) {
    s_mode = MODE_SHOT;
  } else if (SDL_strncmp(s_setting, "game", 4) == 0) {
    s_mode = MODE_GAME;
  }
  /* The game's log keeps quiet by default (wb_log.c); the 3D view's own
     lines, its errors above all, are wanted on the console here. */
  SDL_SetLogPriority(SDL_LOG_CATEGORY_RENDER, s_mode == MODE_SHOT
                                                  ? SDL_LOG_PRIORITY_DEBUG
                                                  : SDL_LOG_PRIORITY_WARN);
  /* And the GPU layer's, which names each WebGPU error (sdl_gpu_web.c). */
  SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, SDL_LOG_PRIORITY_WARN);
  say("page asked for '%s'", s_setting);
}

/* ---- pictures drawn by Scene3dShot ---- */

#define SHOT_DIR "/tmp/gpu3d"
#define SHOT_MOST_ARGS 64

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

/* ---- the game's view ---- */

static SDL_GPUDevice *s_device;
static Scene3dView *s_view;
static Scene3dSkinHost s_skin;
static OverviewSnapshot *s_snap;
static bool s_snapFilled;
static bool s_gameFailed;
static bool s_pictureShown;
static bool s_drawnSince; /* a picture shown since the last web3dFrame */
static Uint64 s_lastNs;
/* Frame times for the log, and the time to the first picture. */
static double s_madeAt, s_frameMs, s_frameMost;
static int s_frames;
static double s_sinceSaid;

static void gameFail(const char *what) {
  say("the 3D view is off: %s: %s", what, SDL_GetError());
  s_gameFailed = true;
  s_pictureShown = false;
  webGpuPageShowCanvas(false);
}

/* Makes the device and the view once the browser's device has come. */
static bool gameReady(SDL_Renderer *renderer) {
  if (s_view != NULL) return true;
  if (s_gameFailed) return false;
  const char *why = NULL;
  if (webGpuPageDeviceFailed(&why)) {
    say("no WebGPU device: %s", why);
    s_gameFailed = true;
    return false;
  }
  if (!webGpuPageDeviceReady()) {
    webGpuPageRequestDevice();
    return false;
  }
  if (s_device == NULL) {
    s_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_WGSL, false, NULL);
    if (s_device == NULL) {
      gameFail("SDL_CreateGPUDevice");
      return false;
    }
  }
  double began = emscripten_get_now();
  /* Low quality draws with one sample a pixel. */
  s_view = scene3dViewCreateSamples(s_device, renderer, 1);
  if (s_view == NULL) {
    gameFail("scene3dViewCreateSamples");
    return false;
  }
  s_madeAt = emscripten_get_now();
  say("view made in %.1f ms", s_madeAt - began);
  scene3dViewSetQuality(s_view, SCENE3D_VIEW_QUALITY_LOW);
  scene3dViewSetMarkedPlayer(s_view, SCENE3D_VIEW_MARK_NONE);
  s_skin.who = "web";
  return true;
}

void web3dGameTake(ClientSim *cs) {
  if (s_mode == MODE_UNREAD) readSetting();
  if (s_mode != MODE_GAME || s_gameFailed || cs == NULL) return;
  if (s_snap == NULL) s_snap = overviewSnapshotCreate();
  if (s_snap == NULL) return;
  clientSimFillOverviewSnapshot(cs, s_snap);
  s_snapFilled = true;
}

static void gameSay(double ms) {
  s_frames++;
  s_frameMs += ms;
  if (ms > s_frameMost) s_frameMost = ms;
  double now = emscripten_get_now();
  if (now - s_sinceSaid >= 5000.0) {
    say("game frames: %d, %.2f ms each on the page's thread for the view, most "
        "%.2f ms, heap %.0f MB",
        s_frames, s_frameMs / s_frames, s_frameMost, web3dHeapBytesJs() / 1048576.0);
    s_frames = 0;
    s_frameMs = s_frameMost = 0.0;
    s_sinceSaid = now;
  }
}

void web3dGameFrame(SDL_Renderer *renderer, const SDL_FRect *rect) {
  if (s_mode != MODE_GAME || renderer == NULL || rect == NULL || !s_snapFilled) return;
  if (!gameReady(renderer)) return;
  double began = emscripten_get_now();
  int outW = 0, outH = 0;
  SDL_GetCurrentRenderOutputSize(renderer, &outW, &outH);
  /* The picture at the canvas's own pixels for the place it fills. */
  webGpuPageMakeCanvas();
  webGpuPageShowCanvas(true);
  int cw = 0, ch = 0;
  if (!webGpuPageFitCanvas(&cw, &ch) || outW <= 0 || outH <= 0) return;
  int w = (int)(rect->w * (float)cw / (float)outW + 0.5f);
  int h = (int)(rect->h * (float)ch / (float)outH + 0.5f);
  if (w < 16 || h < 16) return;
  scene3dSkinHostSync(&s_skin, s_view, "web");
  Uint64 now = SDL_GetTicksNS();
  float dt = s_lastNs == 0 ? 0.0f : (float)(now - s_lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_lastNs = now;
  SDL_Texture *tex = scene3dViewRender(s_view, s_snap, false, w, h, dt);
  SDL_GPUTexture *picture =
      tex != NULL ? SDL_GetPointerProperty(SDL_GetTextureProperties(tex),
                                           WEBSDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL)
                  : NULL;
  if (picture == NULL) {
    if (s_pictureShown) say("no picture this frame: %s", SDL_GetError());
    return;
  }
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
  if (!webGpuPageShowTextureIn(s_device, picture, rect, outW, outH)) return;
  if (!s_pictureShown) {
    s_pictureShown = true;
    say("game picture shown %dx%d, %.1f ms after the view was made", w, h,
        emscripten_get_now() - s_madeAt);
  }
  s_drawnSince = true;
  gameSay(emscripten_get_now() - began);
}

/* ---- the page's frame ---- */

bool web3dShowing(void) {
  if (s_mode == MODE_UNREAD) readSetting();
  return s_mode == MODE_GAME && !s_gameFailed;
}

void web3dFrame(void) {
  if (s_mode == MODE_UNREAD) readSetting();
  if (s_mode == MODE_SHOT) shotFrame();
  if (s_mode == MODE_GAME) {
    /* Out of the game (the menu, the lobby) the picture goes, and comes
       back with the next game frame. */
    if (s_pictureShown && !s_drawnSince) {
      webGpuPageShowCanvas(false);
      s_pictureShown = false;
    }
    s_drawnSince = false;
  }
}
