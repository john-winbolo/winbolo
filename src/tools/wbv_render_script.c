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
 * Name:          wbv_render_script.c
 * Purpose:
 *   WbvRender's -script mode: draws the shots a director
 *   script names (src/director/director_file.h) out of
 *   recordings, through the Log Viewer's embedded reel
 *   (lv_embed.c, lv_embed_shot.c), with no window.
 *
 *   A run reads and checks the whole script, the
 *   recordings and every skin, font, picture and output
 *   folder before it draws, so a fault in any of them costs
 *   no time. Then for each shot:
 *
 *   - its recording is opened in the reel, unless it is
 *     the one open, and the shot's skin made the active one;
 *   - the recording is sought to the warm-up's start (FROM
 *     less the warm-up; the recording's start for a classic
 *     shot or one with the game's panels, so the newswire is
 *     as the recording gives it) and played one entry (20 ms)
 *     at a time to FROM, and on to each frame's entry, the view's
 *     camera moved on after every entry, so it is the same
 *     at a moment whatever the rate. The reel's clock is the
 *     recording's own (lvEmbedSetFixedClock), so the same
 *     span gives the same frames on every run;
 *   - each frame is drawn into a texture, read back, dressed
 *     with the shot's text, images, window and fades
 *     (director_pixels.h) and handed to the frame writer
 *     (wbv_render_out.h): PNG files, or ffmpeg started here.
 *
 *   A card has no recording: its backdrop, images and text.
 *
 *   A script with no 3D view: SDL runs on its dummy video
 *   driver and the reel draws with SDL's software renderer,
 *   so no window opens and the same script gives the same
 *   pixels on any machine.
 *
 *   A script with a 3d shot or a change between the map and
 *   the 3D view is drawn through the graphics card for the
 *   whole run, its other shots too: SDL's GPU renderer with
 *   no window, on the offscreen video driver (main() in
 *   wbv_render.c). Where that driver or a graphics device
 *   cannot be had, the run goes back to the dummy driver and
 *   the software renderer and its 3D shots are left out
 *   (-script-skip-unbuilt) or stop it before the first
 *   picture. Each 3d shot is drawn by a 3D view made
 *   for it alone (lvEmbed3dBegin), so nothing of an earlier
 *   shot is in it but its skin's models, kept while the next
 *   3D shot is in the same skin. The view goes by the steps
 *   and the times it is given (lvEmbed3dSetSteady): it is
 *   drawn once for every entry of the warm-up and of the
 *   shot, the world in it moved on by 20 ms each time, and
 *   once more for each
 *   picture that falls between two entries. So the smoke,
 *   the wrecks, the tracks and the water are under way at
 *   FROM as the recording has them. Its clock (the waves,
 *   the clouds, the trees' sway) is the recording's time.
 *   A shot with a change is drawn by the map's view, which
 *   draws the 3D view as well from the warm-up before its
 *   first change to it, and lays one over the other as the
 *   change has them.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "backend.h"
#include "logviewer.h"
#include "lv_host.h"
#include "tiles.h"
#include "../gui/sdl3/skin_source.h"
#include "director/director_file.h"
#include "director/director_pixels.h"
#include "director/director_camera.h"
#include "director/director_cam3d.h"
#include "../gui/sdl3/overview_hud_layout.h"
#include "wbv_render_args.h"
#include "wbv_render_out.h"
#include "wbv_render_pipe.h"
#include "wbv_render_script.h"

/* The id a skin opened from a folder or archive is made active under. */
#define DIR_SKIN_ID_PREFIX "director:"
/* A map square in pixels at zoom 1, and the squares the classic window's
 * view shows across. */
#define DIR_SQUARE_PX    16
#define DIR_VIEW_SQUARES 16
/* The most skins the scan looks through for a name. */
#define DIR_SKINS_MAX 256
/* How long ffmpeg may take to make the video from the picture files. */
#define DIR_SEQUENCE_VIDEO_LIMIT_MS 3600000u
/* The digits of {frame} in a script's picture names. */
#define DIR_FRAME_DIGITS 5

/* The font text is drawn in unless the file names another. */
#define DIR_DEFAULT_FONT "data/fonts/InterVariable.ttf"

/* The longest a 3D view may take to be made and to build its first ground,
 * by the clock: past it the shot fails. */
#define DIR_3D_MAKE_MS 300000u
/* The 3D view's clock at the recording's start, in seconds: not 0, which the
 * view takes as the wish for its own clock. */
#define DIR_3D_CLOCK_START 1.0
/* A progress line every this many drawings of the 3D view. */
#define DIR_3D_PROGRESS 25

typedef struct DirRun DirRun;

/* A text line made ready for a shot: its letters' coverage and the soft
 * edge round them, laid out as they go in the picture. */
typedef struct DirTextReady {
  float  *mask;           /* mw x mh, NULL for a text not drawn */
  float  *halo;           /* the same size, NULL for no edge */
  int     mw, mh;
  int     left, top;      /* the mask's top left in the picture */
  int     bandX, bandY, bandW, bandH;
  uint8_t colour[3];
  float   fade;
} DirTextReady;

/* An image made ready for a shot: its pixels and where they go. */
typedef struct DirImageReady {
  SDL_Surface *pixels;    /* RGBA32 */
  double       x0, y0, scale;
} DirImageReady;

/* A kind of view a shot can be drawn in. begin sets it up for the shot with
 * the recording at the warm-up's start; warm, when there is one, is called
 * there too, after begin; tick moves it on after each entry of the
 * recording (false on a fault, with err written); draw makes the picture
 * of the moment run->momentMs (NULL on a fault, with err written); end takes
 * it down. With exact set a picture shows its own moment, frame/rate s after
 * FROM, the recording standing at the last entry at or before it; without,
 * it shows the entry nearest that moment. With newswire the recording is
 * played from its start to the warm-up's, so the newswire at FROM is what the
 * lines before gave it. */
typedef struct DirView {
  const char *name;
  bool exact;
  bool newswire;
  bool (*begin)(DirRun *run, const LvDirShot *shot, char *err, size_t errLen);
  void (*warm)(DirRun *run);
  bool (*tick)(DirRun *run, char *err, size_t errLen);
  SDL_Surface *(*draw)(DirRun *run, char *err, size_t errLen);
  void (*end)(DirRun *run);
} DirView;

struct DirRun {
  LvDirector  *file;
  bool         quiet;
  char         folder[LV_DIR_PATH_MAX];  /* the script's, ending in a separator */
  char         logPath[LV_DIR_PATH_MAX];  /* the recording open, "" for none */
  char         shotLog[LV_DIR_SHOTS_MAX][LV_DIR_PATH_MAX];  /* each shot's, "" for a card */
  char         outPattern[LV_DIR_PATH_MAX];
  bool         skip[LV_DIR_SHOTS_MAX];   /* left out: a 3d shot or one with a change */
  char         skinId[LV_DIR_SHOTS_MAX][SKIN_ID_MAX];
  char         skinPath[LV_DIR_SHOTS_MAX][LV_DIR_PATH_MAX];  /* "" for an id */
  /* Whether a shot's map and 3D view are in two skins (lvDirShotTwoSkins),
     and for every shot with the 3D view the 3D view's skin, as its id and its
     folder or archive ("" for the built-in look). */
  bool         twoSkins[LV_DIR_SHOTS_MAX];
  char         skin3dId[LV_DIR_SHOTS_MAX][SKIN_ID_MAX];
  char         skin3dPath[LV_DIR_SHOTS_MAX][LV_DIR_PATH_MAX];
  /* The run's 3D view: -script-skip-unbuilt, why there is no graphics device
     ("" while there may be one), whether the 3D view turned out not to be
     made on the device there is (its shots then left out), and whether the
     recordings are being opened before the first picture. */
  bool         skipUnbuilt;
  char         noGpuWhy[512];
  bool         no3d;
  bool         opening;
  const char  *filePath;                 /* the script's, for its faults */
  /* The host the reel draws through: a window that is only a record in
     memory on the dummy driver (hidden on the offscreen one), and the
     renderer: SDL's software one, or for a run that draws the 3D view its
     GPU one on device, with no window. */
  SDL_Window  *window;
  SDL_Surface *canvas;                   /* the software renderer's */
  SDL_Renderer *renderer;
  SDL_GPUDevice *device;                 /* NULL for the software renderer */
  bool         gpuVideo;                 /* SDL's video can reach a device */
  SDL_Texture *target;                   /* the view's picture */
  const LvDirShot *shot;                 /* the shot being drawn */
  int          shotIndex;                /* its place in the file */
  /* The 3D view of a 3d shot or of a shot with a change: its camera, the
     player its tanks are coloured for (-1 for none), its last drawing and
     that drawing's moment, and for a shot with a change whether it is drawn
     yet and the moment it starts to be. */
  DirCam3d     cam3d;
  int          own3dSlot;
  void        *lastTex;
  uint64_t     lastUs;
  int          drawings;                 /* this shot's, for the progress lines */
  bool         making;                   /* the view is not ready yet */
  Uint64       progressMs;
  bool         mixed;                    /* a shot with a change */
  bool         drawing3d;
  uint64_t     from3dUs;
  int          followSlot;               /* the shot's followed player */
  int          ownSlot;                  /* the shot's own line's player, -1 for none */
  uint64_t     momentUs;                 /* the picture's moment, us of the game */
  DirCam       cam;                      /* the map's camera */
  int          zoom;                     /* the classic view's */
  /* What mapPlay found at FROM: each mapcam line's player and the land. */
  int          mapSlot[LV_DIR_MAPCAMS_MAX];
  int          landBox[4];
  bool         hasLand;
  bool         centred;                  /* the classic camera is on the tank */
  /* The game's panels over a map shot (the hud line): their layout, the
     classic window's zoom they are cut from, and its texture. */
  bool         hudOn;
  OverviewHudLayout hudLay;
  int          hudZoom;
  SDL_Texture *hudTarget;
  Uint64       hudTicks;
  /* What is laid over the view: the shot's text and images, a card's
     backdrop and images made once, and where the pictures go. */
  DirTextReady  texts[LV_DIR_TEXTS_MAX];
  DirImageReady images[LV_DIR_IMAGES_MAX];
  SDL_Surface  *cardBase;                /* RGB24, a card's picture under its text */
  bool          ttfUp;
  bool          writeShots;              /* each shot's own pictures */
  bool          writeSequence;           /* the whole run as one */
  WbvOut       *shotOut;                 /* each shot's pictures as PNG files */
  WbvOut       *seqOut;                  /* the sequence's pictures as PNG files */
  char          seqPattern[LV_DIR_PATH_MAX];
  /* The sequence's pattern split for ffmpeg, which is run in seqFolder (a
     whole path) and given seqName, the rest, from there. */
  char          seqFolder[LV_DIR_PATH_MAX];
  char          seqName[LV_DIR_PATH_MAX];
  int           seqStart[LV_DIR_SHOTS_MAX];
  int           seqTotal;
  char          videoPath[LV_DIR_PATH_MAX];  /* whole path, "" for none */
  bool          wantsRecording;          /* a shot that is not a card */
  Uint64        dressed;                 /* counter time laying things over */
  /* shotvideo: each shot's pictures go into an ffmpeg run as raw video,
     one video a shot, joined after the last one when there is a join line. */
  bool          pipeShots;
  char          shotVideo[LV_DIR_SHOTS_MAX][LV_DIR_PATH_MAX];  /* whole paths */
  char          joinPath[LV_DIR_PATH_MAX];  /* whole path, "" for none */
  char          ffmpegLine[LV_DIR_PATH_MAX];
  char          ffmpegBuf[LV_DIR_PATH_MAX];
  const char   *ffmpeg[LV_DIR_COMMAND_WORDS_MAX];  /* the command's words */
  int           ffmpegWords;
  WbvOut       *pipe;                    /* the shot's ffmpeg, NULL for none */
};

static double dirSecondsOf(uint64_t us);
static bool view3dMake(DirRun *run, const LvDirShot *shot, char *err, size_t errLen);
static bool view3dRender(DirRun *run, uint64_t us, char *err, size_t errLen);

/* After a picture is read back through SDL's GPU renderer: the renderer's
 * commands are sent (its frame presented, though it has no window) and the
 * device left idle. Without, what each frame held was not let go, and
 * memory grew by about the picture's size for every picture. Nothing to do
 * with the software renderer. */
static void dirSettleGpu(const DirRun *run) {
  if (run->device != NULL) {
    SDL_RenderPresent(run->renderer);
    SDL_WaitForGPUIdle(run->device);
  }
}

/* ------------------------------------------------------------------ */
/* Paths                                                               */
/* ------------------------------------------------------------------ */

static bool dirIsAbsolute(const char *path) {
  if (path[0] == '/' || path[0] == '\\') return true;
  return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
         path[1] == ':';
}

/* path as the script names it: from the file's folder unless it is
 * absolute. */
static bool dirResolve(const DirRun *run, const char *path, char *out, size_t outLen) {
  int n;
  if (dirIsAbsolute(path)) {
    n = snprintf(out, outLen, "%s", path);
  } else {
    n = snprintf(out, outLen, "%s%s", run->folder, path);
  }
  return n > 0 && (size_t)n < outLen;
}

static void dirFolderOf(const char *path, char *out, size_t outLen) {
  const char *slash = strrchr(path, '/');
  const char *back = strrchr(path, '\\');
  size_t n;

  if (back != NULL && (slash == NULL || back > slash)) slash = back;
  if (slash == NULL) {
    out[0] = '\0';
    return;
  }
  n = (size_t)(slash - path) + 1;
  if (n >= outLen) n = outLen - 1;
  memcpy(out, path, n);
  out[n] = '\0';
}

/* path made whole: from this program's working folder unless it is
 * absolute. */
static bool dirWholePath(const char *path, char *out, size_t outLen) {
  int n;
  if (dirIsAbsolute(path)) {
    n = snprintf(out, outLen, "%s", path);
  } else {
    char *here = SDL_GetCurrentDirectory();
    n = snprintf(out, outLen, "%s%s", here != NULL ? here : "", path);
    SDL_free(here);
  }
  return n > 0 && (size_t)n < outLen;
}

/* The sequence's pattern split at the last separator before its {frame}:
 * the folder before it made whole, where ffmpeg is run, and the rest, which
 * ffmpeg is given from there. False when either does not fit. */
static bool dirSplitSequence(DirRun *run) {
  const char *frame = strstr(run->seqPattern, "{frame}");
  const char *p, *cut = NULL;
  char folder[LV_DIR_PATH_MAX];
  size_t n;

  if (frame == NULL) frame = run->seqPattern + strlen(run->seqPattern);
  for (p = run->seqPattern; p < frame; p++) {
    if (*p == '/' || *p == '\\') cut = p;
  }
  n = (cut != NULL) ? (size_t)(cut - run->seqPattern) + 1 : 0;
  if (n >= sizeof(folder)) return false;
  memcpy(folder, run->seqPattern, n);
  folder[n] = '\0';
  if (snprintf(run->seqName, sizeof(run->seqName), "%s", run->seqPattern + n) >=
      (int)sizeof(run->seqName)) {
    return false;
  }
  return dirWholePath(folder, run->seqFolder, sizeof(run->seqFolder));
}

/* Pictures handed on so far, for the line dirSayProgress prints. */
static int s_dirPicturesDone;

/* A line once a second on stderr, so whoever watches the run sees it move
 * where nothing else is printed. */
static void dirSayProgress(const DirRun *run) {
  static Uint64 said;
  Uint64 now = SDL_GetTicks();

  if (run->quiet) return;
  if (said == 0) said = now;
  if (now - said >= 1000) {
    said = now;
    fprintf(stderr, "  working: %d pictures done\n", s_dirPicturesDone);
  }
}

static bool dirLooksLikePath(const char *value) {
  return strchr(value, '/') != NULL || strchr(value, '\\') != NULL ||
         value[0] == '.' || dirIsAbsolute(value);
}
/* The skin a shot names: "default" for the built-in look, a folder or an
 * archive, or a skin the scan finds by its id ("user:x"), by the part of the
 * id after the colon, or by its name. Its id into id, and its folder or
 * archive into path: "" for the built-in look, and "" for a skin the scan
 * finds unless scanPath. */
static bool dirFindSkinAs(DirRun *run, const char *value, char *id, char *path,
                          bool scanPath, char *err, size_t errLen) {
  SkinEntry *entries;
  int count, i;
  const char *pick = NULL;
  const char *pickPath = NULL;

  id[0] = '\0';
  path[0] = '\0';
  if (SDL_strcasecmp(value, "default") == 0 || SDL_strcasecmp(value, "builtin") == 0) {
    return true;
  }
  if (dirLooksLikePath(value)) {
    char whole[LV_DIR_PATH_MAX];
    const char *base;
    if (!dirResolve(run, value, whole, sizeof(whole)) ||
        !SDL_GetPathInfo(whole, NULL)) {
      snprintf(err, errLen, "no skin at %.900s", whole);
      return false;
    }
    /* The id names the folder or archive, for the log. */
    base = strrchr(whole, '/');
    base = (base != NULL && base[1] != '\0') ? base + 1 : whole;
    snprintf(id, SKIN_ID_MAX, "%s%.*s", DIR_SKIN_ID_PREFIX,
             (int)(SKIN_ID_MAX - sizeof(DIR_SKIN_ID_PREFIX)), base);
    snprintf(path, LV_DIR_PATH_MAX, "%s", whole);
    return true;
  }

  entries = (SkinEntry *)calloc(DIR_SKINS_MAX, sizeof(SkinEntry));
  if (entries == NULL) {
    snprintf(err, errLen, "out of memory");
    return false;
  }
  count = skinScan(entries, DIR_SKINS_MAX);
  for (i = 0; i < count && pick == NULL; i++) {
    if (!entries[i].pending && SDL_strcasecmp(entries[i].id, value) == 0) {
      pick = entries[i].id;
      pickPath = entries[i].path;
    }
  }
  for (i = 0; i < count && pick == NULL; i++) {
    const char *colon = strchr(entries[i].id, ':');
    if (!entries[i].pending && colon != NULL && SDL_strcasecmp(colon + 1, value) == 0) {
      pick = entries[i].id;
      pickPath = entries[i].path;
    }
  }
  for (i = 0; i < count && pick == NULL; i++) {
    if (!entries[i].pending && SDL_strcasecmp(entries[i].displayName, value) == 0) {
      pick = entries[i].id;
      pickPath = entries[i].path;
    }
  }
  if (pick != NULL) {
    snprintf(id, SKIN_ID_MAX, "%s", pick);
    if (scanPath) snprintf(path, LV_DIR_PATH_MAX, "%s", pickPath);
  } else {
    char list[1024];
    size_t n = 0;
    list[0] = '\0';
    for (i = 0; i < count; i++) {
      int w = snprintf(list + n, sizeof(list) - n, "%s%s", (i > 0) ? ", " : "",
                       entries[i].id);
      if (w < 0 || (size_t)w >= sizeof(list) - n) break;
      n += (size_t)w;
    }
    snprintf(err, errLen, "no skin named \"%s\" (skins found: %s)", value,
             (count > 0) ? list : "none");
  }
  free(entries);
  return pick != NULL;
}

/* The skin a shot is drawn in, or its map in for a shot in two skins. */
static bool dirFindSkin(DirRun *run, int shot, const char *value, char *err,
                        size_t errLen) {
  return dirFindSkinAs(run, value, run->skinId[shot], run->skinPath[shot], false, err,
                       errLen);
}

/* Make shot's skin the active one, and the reel's tiles with it. */
static bool dirUseSkin(DirRun *run, int shot, char *err, size_t errLen) {
  if (!lvEmbedSetSkin(run->skinId[shot], run->skinPath[shot])) {
    snprintf(err, errLen, "the skin %.900s did not open",
             run->skinPath[shot][0] != '\0' ? run->skinPath[shot] : run->skinId[shot]);
    return false;
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The picture writer                                                  */
/* ------------------------------------------------------------------ */

/* The view's pixels as the picture: the view alone for fit exact, otherwise
 * the view in the middle of a size picture of the backdrop (the file's when
 * backdrop is NULL). Whole pixels only: the view is copied, never scaled.
 * NULL with err written. */
static SDL_Surface *dirMakePicture(const LvDirector *d, const uint8_t *backdrop,
                                   SDL_Surface *view, char *err, size_t errLen) {
  SDL_Surface *pic;
  int w = d->fitExact ? view->w : d->width;
  int h = d->fitExact ? view->h : d->height;
  SDL_Rect at;

  pic = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGB24);
  if (pic == NULL) {
    snprintf(err, errLen, "no memory for a %dx%d picture: %s", w, h, SDL_GetError());
    return NULL;
  }
  if (backdrop == NULL) backdrop = d->backdrop;
  SDL_FillSurfaceRect(pic, NULL,
                      SDL_MapSurfaceRGB(pic, backdrop[0], backdrop[1], backdrop[2]));
  at.x = (w - view->w) / 2;
  at.y = (h - view->h) / 2;
  at.w = view->w;
  at.h = view->h;
  /* A copy: what alpha the view's pixels carry is not the picture's. */
  SDL_SetSurfaceBlendMode(view, SDL_BLENDMODE_NONE);
  if (!SDL_BlitSurface(view, NULL, pic, &at)) {
    snprintf(err, errLen, "cannot copy the view into the picture: %s", SDL_GetError());
    SDL_DestroySurface(pic);
    return NULL;
  }
  return pic;
}
static LvDirPic dirPicOf(SDL_Surface *s) {
  LvDirPic p;
  p.px = (uint8_t *)s->pixels;
  p.w = s->w;
  p.h = s->h;
  p.pitch = s->pitch;
  return p;
}

/* A file the script names: from its folder, or failing that from the
 * program's own folder (where data/ is). */
static bool dirFindFile(const DirRun *run, const char *path, char *out, size_t outLen) {
  const char *base;

  if (dirResolve(run, path, out, outLen) && SDL_GetPathInfo(out, NULL)) return true;
  base = SDL_GetBasePath();
  if (!dirIsAbsolute(path) && base != NULL) {
    int n = snprintf(out, outLen, "%s%s", base, path);
    if (n > 0 && (size_t)n < outLen && SDL_GetPathInfo(out, NULL)) return true;
  }
  return false;
}

/* The font file a shot's text is drawn in. */
static bool dirFontPath(const DirRun *run, const LvDirShot *shot, char *out, size_t outLen) {
  return dirFindFile(run, shot->style.font[0] != '\0' ? shot->style.font : DIR_DEFAULT_FONT,
                     out, outLen);
}

/* The coverage of words drawn in font, one line under another, each line
 * lined up by align in a block bw x bh, the block `pad` pixels in from the
 * mask's edges. */
static float *dirTextMask(TTF_Font *font, const char *words, int align, int bw, int pad,
                          int mw, int mh, char *err, size_t errLen) {
  float *mask = (float *)calloc((size_t)mw * (size_t)mh, sizeof(float));
  int skip = TTF_GetFontLineSkip(font);
  const char *p = words;
  int lineNo = 0;

  if (mask == NULL) {
    snprintf(err, errLen, "out of memory for text");
    return NULL;
  }
  for (;;) {
    const char *end = strchr(p, '\n');
    size_t n = (end != NULL) ? (size_t)(end - p) : strlen(p);
    if (n > 0) {
      SDL_Color white = {255, 255, 255, 255};
      SDL_Surface *drawn = TTF_RenderText_Blended(font, p, n, white);
      SDL_Surface *rgba = (drawn != NULL) ? SDL_ConvertSurface(drawn, SDL_PIXELFORMAT_RGBA32)
                                          : NULL;
      int x, y, left, top;
      if (rgba == NULL) {
        snprintf(err, errLen, "the text \"%.200s\" could not be drawn: %s", words,
                 SDL_GetError());
        SDL_DestroySurface(drawn);
        free(mask);
        return NULL;
      }
      left = pad + ((align == LV_DIR_ALIGN_LEFT) ? 0
                    : (align == LV_DIR_ALIGN_RIGHT) ? bw - rgba->w : (bw - rgba->w) / 2);
      top = pad + lineNo * skip;
      for (y = 0; y < rgba->h; y++) {
        const uint8_t *row = (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch;
        int my = top + y;
        if (my < 0 || my >= mh) continue;
        for (x = 0; x < rgba->w; x++) {
          int mx = left + x;
          float a = (float)row[x * 4 + 3] * (1.0f / 255.0f);
          float *m;
          if (mx < 0 || mx >= mw) continue;
          m = &mask[(size_t)my * (size_t)mw + (size_t)mx];
          if (a > *m) *m = a;
        }
      }
      SDL_DestroySurface(rgba);
      SDL_DestroySurface(drawn);
    }
    if (end == NULL) break;
    p = end + 1;
    lineNo++;
  }
  return mask;
}

/* The width of the widest line of words in font, and the number of lines. */
static void dirTextMeasure(TTF_Font *font, const char *words, int *widest, int *lines) {
  const char *p = words;

  *widest = 0;
  *lines = 0;
  for (;;) {
    const char *end = strchr(p, '\n');
    size_t n = (end != NULL) ? (size_t)(end - p) : strlen(p);
    int w = 0, h = 0;
    (*lines)++;
    if (n > 0 && TTF_GetStringSize(font, p, n, &w, &h) && w > *widest) *widest = w;
    if (end == NULL) break;
    p = end + 1;
  }
}

/* Lay out one text line of the shot for a w x h picture. */
static bool dirTextReady(DirRun *run, const LvDirShot *shot, int index, const char *fontPath,
                         int w, int h, char *err, size_t errLen) {
  const LvDirText *t = &shot->text[index];
  const LvDirTextStyle *st = &shot->style;
  DirTextReady *r = &run->texts[index];
  float size = (t->size > 0.0f) ? t->size : st->size;
  float px = size * (float)h;
  float edge, soft;
  TTF_Font *font = NULL;
  int bw = 0, lines = 0, bh, pad, align, left, top, attempt;

  memset(r, 0, sizeof(*r));
  /* A block wider than the picture allows is made smaller to fit. */
  for (attempt = 0; attempt < 4; attempt++) {
    if (px < 1.0f) break;
    font = TTF_OpenFont(fontPath, px);
    if (font == NULL) {
      snprintf(err, errLen, "line %d: the font %.800s did not open: %s", t->line, fontPath,
               SDL_GetError());
      return false;
    }
    TTF_SetFontStyle(font, st->bold ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL);
    TTF_SetFontHinting(font, TTF_HINTING_LIGHT);
    dirTextMeasure(font, t->words, &bw, &lines);
    if ((float)bw <= LV_DIR_TEXT_WIDEST * (float)w || bw == 0) break;
    fprintf(stderr, "  note: line %d: the text is %d pixels wide, more than %.0f%% of the picture: "
           "drawn smaller\n", t->line, bw, LV_DIR_TEXT_WIDEST * 100.0);
    px = (float)floor((double)px * LV_DIR_TEXT_WIDEST * (double)w / (double)bw);
    TTF_CloseFont(font);
    font = NULL;
  }
  if (font == NULL) {
    snprintf(err, errLen, "line %d: the text does not fit the picture", t->line);
    return false;
  }
  bh = (lines - 1) * TTF_GetFontLineSkip(font) + TTF_GetFontHeight(font);
  /* The edge in pixels, at most LV_DIR_HALO_PX_MAX each way (lvDirPixHalo). */
  edge = st->outline;
  soft = st->soft;
  if (edge * px > LV_DIR_HALO_PX_MAX) edge = LV_DIR_HALO_PX_MAX / px;
  if (soft * px > LV_DIR_HALO_PX_MAX) soft = LV_DIR_HALO_PX_MAX / px;
  pad = (st->outline > 0.0f) ? (int)ceil((double)(edge + 3.0f * soft) * px) + 2 : 0;
  lvDirTextPlace(t, w, h, bw, bh, &left, &top, &align);
  r->mw = bw + 2 * pad;
  r->mh = bh + 2 * pad;
  r->left = left - pad;
  r->top = top - pad;
  r->mask = dirTextMask(font, t->words, align, bw, pad, r->mw, r->mh, err, errLen);
  TTF_CloseFont(font);
  if (r->mask == NULL) return false;
  if (st->outline > 0.0f) {
    r->halo = (float *)malloc(sizeof(float) * (size_t)r->mw * (size_t)r->mh);
    if (r->halo == NULL) {
      snprintf(err, errLen, "out of memory for text");
      return false;
    }
    lvDirPixHalo(r->mask, r->mw, r->mh, st->outline * px, st->soft * px, r->halo);
  }
  /* The band: the block with room round it. */
  r->bandX = left - (int)floor(0.35 * px + 0.5);
  r->bandW = bw + 2 * (int)floor(0.35 * px + 0.5);
  r->bandY = top - (int)floor(0.12 * px + 0.5);
  r->bandH = bh + 2 * (int)floor(0.12 * px + 0.5);
  memcpy(r->colour, t->hasColour ? t->colour : st->colour, 3);
  r->fade = (t->fade >= 0.0f) ? t->fade : st->fade;
  return true;
}

/* An image of the shot loaded and placed for a w x h picture. */
static bool dirImageReady(DirRun *run, const LvDirShot *shot, int index, int w, int h,
                          char *err, size_t errLen) {
  const LvDirImage *img = &shot->image[index];
  DirImageReady *r = &run->images[index];
  char path[LV_DIR_PATH_MAX];
  SDL_Surface *loaded;
  size_t n;
  double sx, sy;

  memset(r, 0, sizeof(*r));
  if (!dirFindFile(run, img->path, path, sizeof(path))) {
    snprintf(err, errLen, "line %d: no picture at %.900s", img->line, img->path);
    return false;
  }
  n = strlen(path);
  loaded = (n > 4 && SDL_strcasecmp(path + n - 4, ".bmp") == 0) ? SDL_LoadBMP(path)
                                                                 : SDL_LoadPNG(path);
  if (loaded == NULL) {
    snprintf(err, errLen, "line %d: %.800s is not a PNG or BMP picture: %s", img->line, path,
             SDL_GetError());
    return false;
  }
  r->pixels = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  if (r->pixels == NULL) {
    snprintf(err, errLen, "line %d: %.800s could not be read: %s", img->line, path,
             SDL_GetError());
    return false;
  }
  sx = (double)w / r->pixels->w;
  sy = (double)h / r->pixels->h;
  if (img->fit == LV_DIR_IMAGE_FILL) {
    r->scale = (sx > sy) ? sx : sy;
  } else if (img->fit == LV_DIR_IMAGE_SIZE) {
    r->scale = (double)img->size * h / r->pixels->h;
  } else {
    r->scale = (sx < sy) ? sx : sy;
  }
  r->x0 = (double)img->x * w - r->pixels->w * r->scale * 0.5;
  r->y0 = (double)img->y * h - r->pixels->h * r->scale * 0.5;
  return true;
}

static void dirDressEnd(DirRun *run) {
  int i;

  for (i = 0; i < LV_DIR_TEXTS_MAX; i++) {
    free(run->texts[i].mask);
    free(run->texts[i].halo);
    memset(&run->texts[i], 0, sizeof(run->texts[i]));
  }
  for (i = 0; i < LV_DIR_IMAGES_MAX; i++) {
    if (run->images[i].pixels != NULL) SDL_DestroySurface(run->images[i].pixels);
    memset(&run->images[i], 0, sizeof(run->images[i]));
  }
  if (run->cardBase != NULL) {
    SDL_DestroySurface(run->cardBase);
    run->cardBase = NULL;
  }
}

static bool dirPutImages(DirRun *run, const LvDirShot *shot, SDL_Surface *pic, char *err,
                         size_t errLen) {
  LvDirPic dst = dirPicOf(pic);
  int i;

  for (i = 0; i < shot->imageCount; i++) {
    const DirImageReady *r = &run->images[i];
    if (!lvDirPixPlace(&dst, (const uint8_t *)r->pixels->pixels, r->pixels->w, r->pixels->h,
                       r->pixels->pitch, 4, r->x0, r->y0, r->scale, 1.0f)) {
      snprintf(err, errLen, "out of memory placing an image");
      return false;
    }
  }
  return true;
}

/* The shot's text, images and, for a card, its picture under the text, made
 * once before its first picture. */
static bool dirDressBegin(DirRun *run, const LvDirShot *shot, char *err, size_t errLen) {
  const LvDirector *d = run->file;
  int w = d->width, h = d->height, i;
  char fontPath[LV_DIR_PATH_MAX];

  if (d->fitExact && shot->view == LV_DIR_VIEW_CLASSIC) {
    /* The picture is the view's own size. */
    w = LV_DIR_VIEW_W * lvDirShotZoom(d, shot);
    h = LV_DIR_VIEW_H * lvDirShotZoom(d, shot);
  }
  if (shot->textCount > 0) {
    if (!run->ttfUp) {
      if (!TTF_Init()) {
        snprintf(err, errLen, "the font library did not start: %s", SDL_GetError());
        return false;
      }
      run->ttfUp = true;
    }
    if (!dirFontPath(run, shot, fontPath, sizeof(fontPath))) {
      snprintf(err, errLen, "no font at %.900s",
               shot->style.font[0] != '\0' ? shot->style.font : DIR_DEFAULT_FONT);
      return false;
    }
  }
  for (i = 0; i < shot->textCount; i++) {
    if (!dirTextReady(run, shot, i, fontPath, w, h, err, errLen)) return false;
  }
  for (i = 0; i < shot->imageCount; i++) {
    if (!dirImageReady(run, shot, i, w, h, err, errLen)) return false;
  }
  if (shot->view == LV_DIR_VIEW_CARD) {
    const uint8_t *c = shot->hasBackdrop ? shot->backdrop : d->backdrop;
    run->cardBase = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGB24);
    if (run->cardBase == NULL) {
      snprintf(err, errLen, "no memory for a %dx%d picture: %s", w, h, SDL_GetError());
      return false;
    }
    SDL_FillSurfaceRect(run->cardBase, NULL, SDL_MapSurfaceRGB(run->cardBase, c[0], c[1], c[2]));
    if (!dirPutImages(run, shot, run->cardBase, err, errLen)) return false;
  }
  return true;
}

/* The picture of a shot's frame: the view's pixels (NULL for a card) in the
 * frame as the shot's window says, its images, its text at the moment `at`
 * seconds from its first picture, and its fades. NULL with err written. */
static SDL_Surface *dirDress(DirRun *run, const LvDirShot *shot, SDL_Surface *view,
                             int frame, int frames, char *err, size_t errLen) {
  const LvDirector *d = run->file;
  double at = (double)lvDirFrameMicros(frame, d->rate) / 1.0e6;
  const uint8_t *colour;
  SDL_Surface *pic;
  LvDirPic dst;
  int i, num, den;

  if (shot->view == LV_DIR_VIEW_CARD) {
    pic = SDL_DuplicateSurface(run->cardBase);
    if (pic == NULL) snprintf(err, errLen, "no memory for a picture: %s", SDL_GetError());
  } else if (shot->frameCount > 0) {
    /* The view as a window in the frame, on the shot's backdrop. */
    const uint8_t *c = shot->hasBackdrop ? shot->backdrop : d->backdrop;
    SDL_Surface *rgb = SDL_ConvertSurface(view, SDL_PIXELFORMAT_RGB24);
    float scale = 1.0f, x = 0.5f, y = 0.5f;
    double px, x0, y0;
    pic = SDL_CreateSurface(d->width, d->height, SDL_PIXELFORMAT_RGB24);
    if (pic == NULL || rgb == NULL) {
      snprintf(err, errLen, "no memory for a picture: %s", SDL_GetError());
      SDL_DestroySurface(rgb);
      SDL_DestroySurface(pic);
      return NULL;
    }
    SDL_FillSurfaceRect(pic, NULL, SDL_MapSurfaceRGB(pic, c[0], c[1], c[2]));
    lvDirFrameAt(shot, at, &scale, &x, &y);
    px = (double)scale * d->height / rgb->h;
    x0 = (double)x * d->width - rgb->w * px * 0.5;
    y0 = (double)y * d->height - rgb->h * px * 0.5;
    dst = dirPicOf(pic);
    if (!lvDirPixPlace(&dst, (const uint8_t *)rgb->pixels, rgb->w, rgb->h, rgb->pitch, 3, x0,
                       y0, px, 1.0f)) {
      snprintf(err, errLen, "out of memory placing the view");
      SDL_DestroySurface(rgb);
      SDL_DestroySurface(pic);
      return NULL;
    }
    SDL_DestroySurface(rgb);
  } else {
    pic = dirMakePicture(d, shot->hasBackdrop ? shot->backdrop : NULL, view, err, errLen);
  }
  if (pic == NULL) return NULL;
  dst = dirPicOf(pic);
  if (shot->view != LV_DIR_VIEW_CARD && !dirPutImages(run, shot, pic, err, errLen)) {
    SDL_DestroySurface(pic);
    return NULL;
  }
  for (i = 0; i < shot->textCount; i++) {
    const DirTextReady *r = &run->texts[i];
    const LvDirTextStyle *st = &shot->style;
    float alpha = lvDirTextAlpha(&shot->text[i], at, r->fade);
    if (alpha <= 0.0f || r->mask == NULL) continue;
    if (st->band) {
      lvDirPixFill(&dst, r->bandX, r->bandY, r->bandW, r->bandH, st->bandColour,
                   st->bandOpacity * alpha);
    }
    if (r->halo != NULL) {
      lvDirPixMask(&dst, r->halo, r->mw, r->mh, r->left, r->top, st->outlineColour,
                   st->outlineOpacity * alpha);
    }
    lvDirPixMask(&dst, r->mask, r->mw, r->mh, r->left, r->top, r->colour, alpha);
  }
  if (lvDirFadeAt(shot, frame, frames, d->rate, &num, &den, &colour)) {
    lvDirPixFade(&dst, colour, num, den);
  }
  return pic;
}

/* Writes a shot's picture through the frame writer: as the shot's own, and
 * as its place in the sequence, over the shot before during a cross-fade into
 * this one. With shotvideo the picture goes to the shot's ffmpeg instead. The
 * writer takes the picture (*picp is then NULL). */
static bool dirPutPicture(DirRun *run, int index, int frame, SDL_Surface **picp, char *err,
                          size_t errLen) {
  const LvDirector *d = run->file;
  const LvDirShot *shot = &d->shots[index];
  SDL_Surface *pic = *picp;
  char path[LV_DIR_PATH_MAX];
  LvDirBlend blend;
  int k;

  *picp = NULL;
  s_dirPicturesDone++;
  if (run->pipe != NULL) {
    return wbvOutPut(run->pipe, pic, NULL, frame, err, errLen);
  }
  if (run->writeShots) {
    SDL_Surface *copy = run->writeSequence ? SDL_DuplicateSurface(pic) : pic;
    if (copy == NULL) {
      snprintf(err, errLen, "out of memory for a picture");
      SDL_DestroySurface(pic);
      return false;
    }
    if (!wbvOutPut(run->shotOut, copy, shot->name, frame, err, errLen)) {
      if (copy != pic) SDL_DestroySurface(pic);
      return false;
    }
    if (copy == pic) return true;
  }
  if (!run->writeSequence) {
    SDL_DestroySurface(pic);
    return true;
  }
  k = run->seqStart[index] + frame;
  if (lvDirSequenceAt(d, run->skip, k, &blend) && blend.b == index) {
    /* The shot before wrote its picture here: this one is laid over it. */
    SDL_Surface *loaded, *before;
    LvDirPic a, b;
    if (!wbvOutFramePath(run->seqPattern, "", k, DIR_FRAME_DIGITS, path, sizeof(path))) {
      snprintf(err, errLen, "the sequence's file name is too long");
      SDL_DestroySurface(pic);
      return false;
    }
    loaded = SDL_LoadPNG(path);
    before = (loaded != NULL) ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGB24) : NULL;
    SDL_DestroySurface(loaded);
    if (before == NULL || before->w != pic->w || before->h != pic->h) {
      snprintf(err, errLen, "the cross-fade's picture %.900s could not be read back", path);
      SDL_DestroySurface(before);
      SDL_DestroySurface(pic);
      return false;
    }
    a = dirPicOf(before);
    b = dirPicOf(pic);
    lvDirPixCross(&a, &b, blend.num, blend.den);
    SDL_DestroySurface(pic);
    pic = before;
  }
  return wbvOutPut(run->seqOut, pic, "", k, err, errLen);
}

/* ------------------------------------------------------------------ */
/* The recording                                                       */
/* ------------------------------------------------------------------ */

/* us from the start the reel shows, in seconds. */
static double dirSecondsOf(uint64_t us) {
  return (double)us / 1.0e6;
}

/* One entry on. False when the recording has ended. */
static bool dirStep(void) {
  uint32_t before = lvEmbedNowMs();
  lvEmbedStepTicks(1);
  return lvEmbedNowMs() > before;
}

/* The slot of the player of that name in the game now; -1 with err written
 * for none. */
static int dirNamedSlot(const char *want, uint32_t fromMs, char *err, size_t errLen) {
  int slot = lvEmbedSlotOfName(want);
  if (slot < 0) {
    snprintf(err, errLen, "no player named \"%s\" is in the game at %.2f s", want,
             fromMs / 1000.0);
  }
  return slot;
}

/* The followed player's slot at the moment the recording stands at: by name
 * when the shot names one, the slot it gives otherwise. -1 with err written
 * when nobody of that name is in the game. */
static int dirFollowSlot(const LvDirShot *shot, char *err, size_t errLen) {
  if (shot->followName[0] == '\0') return shot->followSlot;
  return dirNamedSlot(shot->followName, shot->fromMs, err, errLen);
}

/* With -script-skip-unbuilt, before the first picture: the 3D view cannot be
 * made on the graphics device there is, so every shot with it is left out,
 * said once, and the fades and the sequence's pictures are worked out again
 * for the shots left. False, with the fault printed, when none is left or a
 * fade no longer fits. */
static bool dirLeaveOut3d(DirRun *run) {
  LvDirector *d = run->file;
  char err[1024];
  int i, left = 0, drawn = 0;

  run->no3d = true;
  for (i = 0; i < d->shotCount; i++) {
    if (run->skip[i]) continue;
    if (lvDirShotHas3d(&d->shots[i])) {
      run->skip[i] = true;
      left++;
    } else {
      drawn++;
    }
  }
  if (!run->quiet && left > 0) {
    fprintf(stderr, "warning: the 3D view cannot be made on the graphics device: %d shot%s "
                    "with it left out\n", left, left == 1 ? "" : "s");
  }
  if (drawn == 0) {
    fprintf(stderr, "WbvRender: %s: no shot is left to draw\n", run->filePath);
    return false;
  }
  if (!lvDirCheckFades(d, run->skip, err, sizeof(err))) {
    fprintf(stderr, "WbvRender: %s: %s\n", run->filePath, err);
    return false;
  }
  if (run->writeSequence) {
    run->seqTotal = lvDirSequencePlan(d, run->skip, run->seqStart);
  }
  return true;
}

/* Opens the recording at path in the reel, unless it is the one open. */
static bool dirOpenRecording(DirRun *run, const char *path) {
  SDL_IOStream *io;
  Sint64 size;
  uint8_t *zip;

  if (strcmp(run->logPath, path) == 0) return true;
  if (!run->quiet) fprintf(stderr, "  recording %s\n", path);
  lvEmbedClassicEnd();
  lvEmbedEndMapCamera();
  if (run->device != NULL) lvEmbed3dEnd();
  lvEmbedEnd();
  run->logPath[0] = '\0';
  io = SDL_IOFromFile(path, "rb");
  size = (io != NULL) ? SDL_GetIOSize(io) : -1;
  zip = (size > 0) ? (uint8_t *)malloc((size_t)size) : NULL;
  if (zip == NULL || SDL_ReadIO(io, zip, (size_t)size) != (size_t)size) {
    fprintf(stderr, "WbvRender: cannot read the recording %s\n", path);
    free(zip);
    if (io != NULL) SDL_CloseIO(io);
    return false;
  }
  SDL_CloseIO(io);
  if (!lvEmbedBegin(run->window, run->renderer, zip, (size_t)size, run->file->width,
                    run->file->height)) {
    fprintf(stderr, "WbvRender: %s is not a recording the viewer can load (or the data "
                    "folder beside WbvRender is missing)\n", path);
    return false;
  }
  lvEmbedPause();
  lvEmbedSetFixedClock(true);
  if (run->device != NULL && !run->no3d) {
    if (!lvEmbed3dAvailable()) {
      /* Found while the recordings are opened, before the first picture,
         the 3D shots can still be left out; later the run stops. */
      if (!run->skipUnbuilt || !run->opening) {
        fprintf(stderr, "WbvRender: the 3D view cannot be made on the graphics device%s\n",
                run->opening ? " (-script-skip-unbuilt leaves the 3D shots out)" : "");
        lvEmbedEnd();
        return false;
      }
      if (!dirLeaveOut3d(run)) {
        lvEmbedEnd();
        return false;
      }
      snprintf(run->logPath, sizeof(run->logPath), "%s", path);
      return true;
    }
    /* Every picture written: the view goes by the steps it is given, and
       the views made one after another keep their shaders. */
    lvEmbed3dSetSteady(true);
  }
  snprintf(run->logPath, sizeof(run->logPath), "%s", path);
  return true;
}

/* Whether every shot drawn from the recording open lies inside it. */
static bool dirCheckSpans(DirRun *run, const char *filePath) {
  const LvDirector *d = run->file;
  uint32_t cur = 0, len = 0;
  int i;

  lvEmbedGetProgress(&cur, &len);
  for (i = 0; i < d->shotCount; i++) {
    const LvDirShot *shot = &d->shots[i];
    if (run->skip[i] || shot->view == LV_DIR_VIEW_CARD) continue;
    if (strcmp(run->shotLog[i], run->logPath) != 0) continue;
    if (shot->toMs > len) {
      fprintf(stderr, "WbvRender: %s: line %d: shot %s ends at %.2f s, after the "
                      "recording's end at %.2f s\n",
              filePath, shot->line, shot->name, shot->toMs / 1000.0, len / 1000.0);
      return false;
    }
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The map: the viewer's 2D map at any zoom, with the shot's camera     */
/* ------------------------------------------------------------------ */

/* The players and the land found at FROM (mapPlay) put into the camera, which
 * dirCamReset has emptied. */
static void mapPlayNames(DirRun *run, const LvDirShot *shot) {
  int i;
  for (i = 0; i < shot->mapCamCount && i < LV_DIR_MAPCAMS_MAX; i++) {
    run->cam.slot[i] = run->mapSlot[i];
  }
  if (run->hasLand) {
    dirCamSetLand(&run->cam, run->landBox[0], run->landBox[1], run->landBox[2],
                  run->landBox[3], run->file->width, run->file->height);
  }
}

/* The tanks on the map now, where the camera finds them. */
static void mapNoteTanks(DirRun *run) {
  int slot;
  float x, y;

  for (slot = 0; slot < DIR_CAM_TANKS; slot++) {
    if (lvEmbedTankPlace(slot, &x, &y)) dirCamNoteTank(&run->cam, slot, x, y);
  }
}

/* The players the mapcam lines follow by name, found among those in the
 * game now, and the land, as the recording stands at FROM. */
static bool mapPlay(DirRun *run, const LvDirShot *shot, char *err, size_t errLen) {
  int i, x0, y0, x1, y1;

  dirCamReset(&run->cam, shot, run->file->width, run->file->height);
  for (i = 0; i < shot->mapCamCount; i++) {
    const LvDirMapCam *cam = &shot->mapCam[i];
    run->mapSlot[i] = cam->slot;
    if (cam->kind == LV_DIR_MAPCAM_FOLLOW && cam->name[0] != '\0') {
      run->mapSlot[i] = dirNamedSlot(cam->name, shot->fromMs, err, errLen);
      if (run->mapSlot[i] < 0) return false;
    }
  }
  if (lvEmbedLandBox(&x0, &y0, &x1, &y1)) {
    run->landBox[0] = x0;
    run->landBox[1] = y0;
    run->landBox[2] = x1;
    run->landBox[3] = y1;
    run->hasLand = true;
  } else {
    run->hasLand = false;
  }
  mapPlayNames(run, shot);
  return true;
}

static bool mapBegin(DirRun *run, const LvDirShot *shot, char *err, size_t errLen) {
  const LvDirector *d = run->file;

  /* A shot with an own line is drawn from that player's side, as the game
     shows it; one without in the team colours. */
  lvEmbedSetMapOptions(run->ownSlot < 0, shot->ground == LV_DIR_GROUND_SIMPLE, true);
  lvEmbedSetOwnSlot(run->ownSlot);
  run->target = SDL_CreateTexture(run->renderer, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_TARGET, d->width, d->height);
  if (run->target == NULL) {
    snprintf(err, errLen, "cannot make the map's %dx%d texture: %s", d->width, d->height,
             SDL_GetError());
    return false;
  }
  /* A shot with a change draws the 3D view as well, from the warm-up before
     its first change to it, to a whole entry, as the view is drawn after
     each. */
  run->mixed = shot->changeCount > 0;
  run->drawing3d = false;
  if (run->mixed) {
    uint64_t warmUs = (uint64_t)lvEmbedNowMs() * 1000u;
    run->from3dUs = (uint64_t)(lvDir3dFrom(shot) * 1.0e6 + 0.5);
    run->from3dUs = run->from3dUs / (1000u * LV_DIR_TICK_MS) * (1000u * LV_DIR_TICK_MS);
    /* The tanks where the map's camera finds them, for the change's place
       in the view's first drawing. */
    mapNoteTanks(run);
    if (!view3dMake(run, shot, err, errLen)) return false;
    run->drawing3d = run->from3dUs <= warmUs;
  }
  return true;
}

/* At the warm-up's start: the tanks there are where the camera finds them. */
static void mapWarm(DirRun *run) {
  mapNoteTanks(run);
}

static bool mapTick(DirRun *run, char *err, size_t errLen) {
  mapNoteTanks(run);
  /* The panels' newswire, as the classic view moves its own on. */
  if (run->hudOn) lvEmbedClassicTick();
  if (run->mixed) {
    uint64_t now = (uint64_t)lvEmbedNowMs() * 1000u;
    if (!run->drawing3d && now >= run->from3dUs) {
      /* The 3D view's first drawing: it finds the world afresh, as a 3d
         shot's does at its warm-up's start, one entry on from the last. */
      lvEmbed3dRestart();
      run->lastUs = now - 1000u * LV_DIR_TICK_MS;
      run->drawing3d = true;
    }
    if (run->drawing3d) return view3dRender(run, now, err, errLen);
  }
  return true;
}

/* The map's camera at us: its zoom and the top left corner of the picture in
 * pixels of the map at 1x, held inside the map. False when the map cannot be
 * put there. */
static bool mapPlace(DirRun *run, uint64_t us, float *zoom, float *left, float *top) {
  const LvDirector *d = run->file;
  float x, y;

  *left = 0.0f;
  *top = 0.0f;
  dirCamMap(&run->cam, run->shot, dirSecondsOf(us), run->followSlot, d->width, d->height,
            zoom, &x, &y);
  return lvEmbedSetMapCamera(d->width, d->height, *zoom, x - (float)d->width * 0.5f / *zoom,
                             y - (float)d->height * 0.5f / *zoom, left, top);
}

static SDL_Surface *mapDraw(DirRun *run, char *err, size_t errLen) {
  const LvDirector *d = run->file;
  float zoom, left = 0.0f, top = 0.0f;
  void *tex = NULL;
  int srcX = 0, srcY = 0, srcW = 0, srcH = 0, k;
  SDL_FRect src, dst;
  float s[4], dd[4];
  SDL_Surface *raw, *pixels;
  bool whole, scene = false;
  float share = 1.0f;

  if (run->mixed && run->drawing3d) {
    /* A picture on an entry was drawn by that entry's tick. */
    if (run->momentUs != run->lastUs || run->lastTex == NULL) {
      if (!view3dRender(run, run->momentUs, err, errLen)) return NULL;
    }
    scene = lvEmbed3dSceneShown();
    share = lvEmbed3dMapShare();
  }
  dd[0] = 0.0f; dd[1] = 0.0f; dd[2] = (float)d->width; dd[3] = (float)d->height;
  if (scene && share <= 0.0f) {
    /* The 3D view alone: no map under it. */
    SDL_SetRenderTarget(run->renderer, run->target);
    lvEmbed3dPut(run->lastTex, dd, 1.0f);
    if (!run->hudOn) lvEmbedDrawPanelsFor(run->followSlot, dd);
    goto readBack;
  }
  if (!mapPlace(run, run->momentUs, &zoom, &left, &top) ||
      !lvEmbedFrameTexture(&tex, NULL, NULL, &srcX, &srcY, &srcW, &srcH) || tex == NULL) {
    snprintf(err, errLen, "cannot draw the map: %s", SDL_GetError());
    return NULL;
  }
  /* The part of the map the picture shows, in pixels of the map at 1x: from
     the whole pixel the view was panned to, plus the part of one. */
  src.x = (float)srcX + (left - SDL_floorf(left));
  src.y = (float)srcY + (top - SDL_floorf(top));
  src.w = (float)d->width / zoom;
  src.h = (float)d->height / zoom;
  dst.x = 0.0f;
  dst.y = 0.0f;
  dst.w = (float)d->width;
  dst.h = (float)d->height;
  k = lvEmbedTexelScale();
  whole = SDL_fabsf(zoom - (float)k) < 1.0e-4f && src.x == SDL_floorf(src.x) &&
          src.y == SDL_floorf(src.y);
  SDL_SetRenderTarget(run->renderer, run->target);
  SDL_SetRenderDrawColor(run->renderer, 0, 0, 0, 255);
  SDL_RenderClear(run->renderer);
  /* Pixel for pixel at a whole zoom; made smaller with linear filtering at
     any other, the target being drawn at the zoom rounded up. */
  SDL_SetTextureScaleMode((SDL_Texture *)tex,
                          whole ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
  SDL_SetTextureBlendMode((SDL_Texture *)tex, SDL_BLENDMODE_NONE);
  {
    /* The texture holds k of its pixels to each pixel of the map at 1x. */
    SDL_FRect texSrc = {src.x * (float)k, src.y * (float)k, src.w * (float)k,
                        src.h * (float)k};
    SDL_RenderTexture(run->renderer, (SDL_Texture *)tex, &texSrc, &dst);
  }
  s[0] = src.x; s[1] = src.y; s[2] = src.w; s[3] = src.h;
  dd[0] = dst.x; dd[1] = dst.y; dd[2] = dst.w; dd[3] = dst.h;
  lvEmbedDrawMapNumbers(s, dd);
  lvEmbedDrawTankLabels(s, dd);
  /* Through a change the 3D picture over the map, by what is left of its
     share of the picture, as the viewer draws the change. */
  if (scene) lvEmbed3dPut(run->lastTex, dd, 1.0f - share);
  /* The scenario's panel (the panel line) over the map; with the game's
     panels it goes over theirs instead (panelOver). */
  if (!run->hudOn) lvEmbedDrawPanelsFor(run->followSlot, dd);
readBack:
  raw = SDL_RenderReadPixels(run->renderer, NULL);
  SDL_SetRenderTarget(run->renderer, NULL);
  dirSettleGpu(run);
  if (raw == NULL) {
    snprintf(err, errLen, "cannot read the map back: %s", SDL_GetError());
    return NULL;
  }
  pixels = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGB24);
  SDL_DestroySurface(raw);
  if (pixels == NULL) snprintf(err, errLen, "cannot read the map back: %s", SDL_GetError());
  return pixels;
}

static void mapEnd(DirRun *run) {
  lvEmbedEndMapCamera();
  if (run->mixed) {
    lvEmbed3dEnd();
    run->lastTex = NULL;
    run->mixed = false;
    run->drawing3d = false;
  }
  if (run->target != NULL) {
    SDL_DestroyTexture(run->target);
    run->target = NULL;
  }
}

static const DirView s_mapView = {
  "map", true, false, mapBegin, mapWarm, mapTick, mapDraw, mapEnd
};

/* ------------------------------------------------------------------ */
/* The classic view: the game's own window, as the ` key shows it      */
/* ------------------------------------------------------------------ */

/* An RGB24 copy of a render target texture. NULL with err written. */
static SDL_Surface *dirReadTarget(DirRun *run, SDL_Texture *target, const char *what,
                                  char *err, size_t errLen) {
  SDL_Surface *raw, *rgb;

  SDL_SetRenderTarget(run->renderer, target);
  raw = SDL_RenderReadPixels(run->renderer, NULL);
  SDL_SetRenderTarget(run->renderer, NULL);
  dirSettleGpu(run);
  if (raw == NULL) {
    snprintf(err, errLen, "cannot read %s back: %s", what, SDL_GetError());
    return NULL;
  }
  rgb = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGB24);
  SDL_DestroySurface(raw);
  if (rgb == NULL) snprintf(err, errLen, "no memory for a picture: %s", SDL_GetError());
  return rgb;
}

/* Centre the camera on the followed tank, as the viewer does when its game
 * view opens. The viewer's camera stays where it was while the tank is not on
 * the map (not yet in the game, or dead), which would make a shot's pictures
 * depend on the shot before it; so until the tank is there the camera is on
 * the middle of the map (at the shot's start), and it centres on the tank
 * the first entry the tank is there. */
static void classicFindTank(DirRun *run, bool atStart) {
  if (lvEmbedTankPlace(run->followSlot, NULL, NULL)) {
    lvEmbedClassicFollow(run->followSlot, true);
    run->centred = true;
  } else if (atStart) {
    lvEmbedClassicLook(run->followSlot,
                       (DIR_CAM_MAP_SQUARES - DIR_VIEW_SQUARES) / 2 * DIR_SQUARE_PX,
                       (DIR_CAM_MAP_SQUARES - DIR_VIEW_SQUARES) / 2 * DIR_SQUARE_PX);
    run->centred = false;
  }
}

static bool classicBegin(DirRun *run, const LvDirShot *shot, char *err, size_t errLen) {
  int pixelZoom;

  run->zoom = (shot->frameCount > 0) ? lvDirWindowZoom(shot, run->file->height)
                                     : lvDirShotZoom(run->file, shot);
  pixelZoom = lvEmbedClassicBegin(run->zoom, false);
  if (pixelZoom != run->zoom) {
    snprintf(err, errLen, "the view came up at %dx, not %dx", pixelZoom, run->zoom);
    return false;
  }
  run->target = SDL_CreateTexture(run->renderer, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_TARGET,
                                  LV_DIR_VIEW_W * run->zoom, LV_DIR_VIEW_H * run->zoom);
  if (run->target == NULL) {
    snprintf(err, errLen, "cannot make the view's %dx%d texture: %s",
             LV_DIR_VIEW_W * run->zoom, LV_DIR_VIEW_H * run->zoom, SDL_GetError());
    return false;
  }
  SDL_SetTextureScaleMode(run->target, SDL_SCALEMODE_NEAREST);
  return true;
}

/* A classic shot with mapcam lines: the view's middle where the lines put it
 * at the moment the recording stands at, a tank's place or a point, gliding
 * between them as a map shot's camera does. The window's zoom stays whole, so
 * a line's ZOOM is not used. */
static void classicPlace(DirRun *run) {
  float x, y;

  mapNoteTanks(run);
  dirCamClassic(&run->cam, run->shot, dirSecondsOf((uint64_t)lvEmbedNowMs() * 1000u),
                run->followSlot, &x, &y);
  lvEmbedClassicLook(run->followSlot,
                     (int)lroundf(x) - DIR_VIEW_SQUARES * DIR_SQUARE_PX / 2,
                     (int)lroundf(y) - DIR_VIEW_SQUARES * DIR_SQUARE_PX / 2);
}

/* At the warm-up's start: the static starts over, and the camera is put on
   the followed tank, or where the shot's mapcam lines put it. */
static void classicWarm(DirRun *run) {
  lvEmbedClassicRestartStatic();
  if (run->shot->mapCamCount > 0) {
    dirCamReset(&run->cam, run->shot, run->file->width, run->file->height);
    mapPlayNames(run, run->shot);
    classicPlace(run);
  } else {
    classicFindTank(run, true);
  }
}

static bool classicTick(DirRun *run, char *err, size_t errLen) {
  (void)err;
  (void)errLen;
  if (run->shot->mapCamCount > 0) {
    classicPlace(run);
  } else if (run->centred) {
    lvEmbedClassicFollow(run->followSlot, false);
  } else {
    classicFindTank(run, false);
  }
  lvEmbedClassicTick();
  return true;
}

static SDL_Surface *classicDraw(DirRun *run, char *err, size_t errLen) {
  if (!lvEmbedClassicDraw(run->target, run->ownSlot)) {
    snprintf(err, errLen, "cannot draw the view: %s", SDL_GetError());
    return NULL;
  }
  /* The scenario's panel (the panel line) over the whole window. */
  if (run->shot->panel) {
    float dst[4] = {0.0f, 0.0f, (float)(LV_DIR_VIEW_W * run->zoom),
                    (float)(LV_DIR_VIEW_H * run->zoom)};
    SDL_SetRenderTarget(run->renderer, run->target);
    lvEmbedDrawPanelsFor(run->followSlot, dst);
    SDL_SetRenderTarget(run->renderer, NULL);
  }
  return dirReadTarget(run, run->target, "the view", err, errLen);
}

static void classicEnd(DirRun *run) {
  lvEmbedClassicEnd();
  if (run->target != NULL) {
    SDL_DestroyTexture(run->target);
    run->target = NULL;
  }
}

static const DirView s_classicView = {
  "classic", false, true, classicBegin, classicWarm, classicTick, classicDraw, classicEnd
};

/* ------------------------------------------------------------------ */
/* The 3D view: the viewer's own, with the shot's camera               */
/* ------------------------------------------------------------------ */

/* For a shot with a change: where the change is at us, over the map as its
 * camera has it then. False, with err written, when the map's camera cannot
 * be put there, so the change has no map to turn down over. */
static bool view3dChange(DirRun *run, uint64_t us, char *err, size_t errLen) {
  const LvDirector *d = run->file;
  float zoom = 1.0f, left = 0.0f, top = 0.0f;
  double place = lvDirChangePlace(run->shot, dirSecondsOf(us));

  if (!mapPlace(run, us, &zoom, &left, &top)) {
    snprintf(err, errLen, "cannot put the map's camera for the change at %.3f s: %s",
             dirSecondsOf(us), SDL_GetError());
    return false;
  }
  lvEmbed3dChange((float)place, (left + (float)d->width * 0.5f / zoom) / DIR_SQUARE_PX,
                  (top + (float)d->height * 0.5f / zoom) / DIR_SQUARE_PX,
                  DIR_SQUARE_PX * zoom, (float)d->height);
  return true;
}

/* Draws the scene of the moment us, with the recording standing at the last
 * entry at or before it, the world moved on from the last drawing. */
static bool view3dRender(DirRun *run, uint64_t us, char *err, size_t errLen) {
  const LvDirector *d = run->file;
  double step = (us > run->lastUs) ? (double)(us - run->lastUs) / 1.0e6 : 0.0;
  double clock = DIR_3D_CLOCK_START + dirSecondsOf(us);
  DirCam3dAt at;

  if (run->mixed && !view3dChange(run, us, err, errLen)) return false;
  dirCam3dAt(&run->cam3d, dirSecondsOf(us), &at);
  lvEmbed3dSetCamera(at.fromSlot, at.fromX, at.fromY, at.fromHeading, at.fromTrack,
                     at.toSlot, at.toX, at.toY, at.toHeading, at.toTrack, at.share,
                     at.slide, at.zoom, at.low);
  lvEmbed3dSetShowMines(!run->shot->minesHidden);
  run->lastTex = lvEmbed3dFrame(d->width, d->height, (float)step, (float)clock,
                                run->own3dSlot);
  run->lastUs = us;
  run->drawings++;
  if (run->drawings % DIR_3D_PROGRESS == 0 && !run->quiet && !run->making) {
    Uint64 now = SDL_GetTicks();
    fprintf(stderr, "  ... %.2f s of the recording, %.0f ms a drawing\n", dirSecondsOf(us),
            (double)(now - run->progressMs) / DIR_3D_PROGRESS);
    run->progressMs = now;
  }
  if (run->lastTex == NULL) {
    snprintf(err, errLen, "the 3D view drew nothing at %.3f s", dirSecondsOf(us));
    return false;
  }
  return true;
}

/* The shot's camera lines read, each player named by name found among those
 * in the game now (the recording at FROM). */
static bool view3dPlay(DirRun *run, const LvDirShot *shot, int followSlot, char *err,
                       size_t errLen) {
  int nameSlot[LV_DIR_CAMERAS_MAX];
  int i;

  for (i = 0; i < shot->cameraCount && i < LV_DIR_CAMERAS_MAX; i++) {
    nameSlot[i] = -1;
    if (shot->cameraName[i][0] != '\0') {
      nameSlot[i] = dirNamedSlot(shot->cameraName[i], shot->fromMs, err, errLen);
      if (nameSlot[i] < 0) return false;
    }
  }
  return dirCam3dSet(&run->cam3d, shot, followSlot, nameSlot, err, errLen);
}

/* A 3D view of its own for the shot, made with the quality's samples a pixel
 * in the shot's 3D skin, and its ground in sight built whole in its first
 * drawing, at the warm-up's start with the world standing. */
static bool view3dMake(DirRun *run, const LvDirShot *shot, char *err, size_t errLen) {
  uint64_t warmUs = (uint64_t)lvEmbedNowMs() * 1000u;
  int index = run->shotIndex;
  Uint64 began;

  run->drawings = 0;
  run->lastTex = NULL;
  if (!lvEmbed3dBegin(shot->quality, lvDirQualitySamples(shot->quality),
                      run->skin3dPath[index])) {
    if (run->skin3dPath[index][0] != '\0') {
      snprintf(err, errLen, "the 3D view could not be made in the skin %.900s (the skin "
                            "did not open, or the view cannot be made on this device)",
               run->skin3dPath[index]);
    } else {
      snprintf(err, errLen, "the 3D view could not be made on this device");
    }
    return false;
  }
  run->lastUs = warmUs;
  run->making = true;
  began = SDL_GetTicks();
  for (;;) {
    char drawErr[256];
    /* A map that cannot be put in place is a fault now, not a view still
       being made. */
    if (run->mixed && !view3dChange(run, warmUs, err, errLen)) {
      run->making = false;
      return false;
    }
    if (view3dRender(run, warmUs, drawErr, sizeof(drawErr))) break;
    if (!lvEmbed3dIsOn()) {
      snprintf(err, errLen, "the 3D view could not be made on this device");
      run->making = false;
      return false;
    }
    if (SDL_GetTicks() - began > DIR_3D_MAKE_MS) {
      snprintf(err, errLen, "the 3D view was not ready after %u s", DIR_3D_MAKE_MS / 1000u);
      run->making = false;
      return false;
    }
    SDL_Delay(5);
  }
  run->making = false;
  if (!run->quiet) {
    fprintf(stderr, "  3D view ready in %.1f s, %d samples a pixel\n",
            (double)(SDL_GetTicks() - began) / 1000.0, lvDirQualitySamples(shot->quality));
  }
  /* What that drawing left behind is forgotten: the warm-up's first entry
     finds the world afresh, however many drawings the view took to be
     ready. */
  lvEmbed3dRestart();
  run->drawings = 0;
  run->progressMs = SDL_GetTicks();
  return true;
}

static bool view3dBegin(DirRun *run, const LvDirShot *shot, char *err, size_t errLen) {
  const LvDirector *d = run->file;

  run->mixed = false;
  run->target = SDL_CreateTexture(run->renderer, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_TARGET, d->width, d->height);
  if (run->target == NULL) {
    snprintf(err, errLen, "cannot make the %dx%d texture the 3D view is read back "
                          "through: %s", d->width, d->height, SDL_GetError());
    return false;
  }
  return view3dMake(run, shot, err, errLen);
}

static bool view3dTick(DirRun *run, char *err, size_t errLen) {
  return view3dRender(run, (uint64_t)lvEmbedNowMs() * 1000u, err, errLen);
}

static SDL_Surface *view3dDraw(DirRun *run, char *err, size_t errLen) {
  const LvDirector *d = run->file;
  float all[4] = {0.0f, 0.0f, (float)d->width, (float)d->height};

  /* A picture on an entry was drawn by that entry's tick. */
  if (run->momentUs != run->lastUs || run->lastTex == NULL) {
    if (!view3dRender(run, run->momentUs, err, errLen)) return NULL;
  }
  /* Copied whole into a texture the renderer reads back, with the
     scenario's panel (the panel line) over it, its compass turned with the
     camera. */
  if (!SDL_SetRenderTarget(run->renderer, run->target)) {
    snprintf(err, errLen, "cannot draw into the read-back texture: %s", SDL_GetError());
    return NULL;
  }
  lvEmbed3dPut(run->lastTex, all, 1.0f);
  lvEmbedDrawPanelsFor(run->followSlot, all);
  return dirReadTarget(run, run->target, "the 3D view", err, errLen);
}

static void view3dEnd(DirRun *run) {
  lvEmbed3dEnd();
  run->lastTex = NULL;
  if (run->target != NULL) {
    SDL_DestroyTexture(run->target);
    run->target = NULL;
  }
}

static const DirView s_view3d = {
  "3D", true, false, view3dBegin, NULL, view3dTick, view3dDraw, view3dEnd
};

/* ------------------------------------------------------------------ */
/* The game's panels over the map (the hud line)                        */
/* ------------------------------------------------------------------ */

/* Whether a shot's pictures get the game's panels: a map shot with its hud
 * line on, in a picture large enough for the game to draw them
 * (overviewHudLayout), their layout then in run->hudLay. */
static bool hudWanted(DirRun *run, const LvDirShot *shot, const DirView *view) {
  const LvDirector *d = run->file;

  if (!shot->hud || view != &s_mapView) return false;
  if (!overviewHudLayout(d->width, d->height, false, &run->hudLay)) {
    if (!run->quiet) {
      fprintf(stderr, "  note: a %dx%d picture is too small for the game's panels; the "
                      "shot has none\n", d->width, d->height);
    }
    return false;
  }
  return true;
}

/* The classic window the panels are cut from, set up beside the map at the
 * panels' scale rounded up, so that its pieces are only ever made smaller.
 * Its newswire is moved on with the recording from here. */
static bool hudBegin(DirRun *run, char *err, size_t errLen) {
  int zoom = (int)ceilf(run->hudLay.scale);

  if (zoom < 1) zoom = 1;
  if (zoom > LV_DIR_ZOOM_MAX) zoom = LV_DIR_ZOOM_MAX;
  run->hudTicks = 0;
  run->hudZoom = lvEmbedClassicBegin(zoom, true);
  if (run->hudZoom != zoom) {
    snprintf(err, errLen, "the classic window for the game's panels came up at %dx, not %dx",
             run->hudZoom, zoom);
    return false;
  }
  lvEmbedClassicRestartStatic();
  run->hudTarget = SDL_CreateTexture(run->renderer, SDL_PIXELFORMAT_ARGB8888,
                                     SDL_TEXTUREACCESS_TARGET, LV_DIR_VIEW_W * zoom,
                                     LV_DIR_VIEW_H * zoom);
  if (run->hudTarget == NULL) {
    snprintf(err, errLen, "cannot make the %dx%d texture of the game's panels: %s",
             LV_DIR_VIEW_W * zoom, LV_DIR_VIEW_H * zoom, SDL_GetError());
    return false;
  }
  run->hudOn = true;
  if (!run->quiet) {
    fprintf(stderr, "  the game's panels: cut from the classic window at %dx, laid out at "
                    "scale %.3f\n", zoom, (double)run->hudLay.scale);
  }
  return true;
}

static void hudEnd(DirRun *run) {
  if (run->hudZoom > 0) {
    lvEmbedClassicEnd();
    run->hudZoom = 0;
  }
  if (run->hudTarget != NULL) {
    SDL_DestroyTexture(run->hudTarget);
    run->hudTarget = NULL;
  }
  run->hudOn = false;
}

/* The view's picture with the game's panels over it, at their share of the
 * picture's moment (lvDirHudAlpha): view itself when they are not shown.
 * view is taken either way. NULL with err written. */
static SDL_Surface *hudOver(DirRun *run, SDL_Surface *view, char *err, size_t errLen) {
  float alpha = lvDirHudAlpha(run->shot, dirSecondsOf(run->momentUs), run->file->rate);
  SDL_Surface *classic;
  LvDirPic dst, src;
  bool ok;

  if (alpha <= 0.0f) return view;
  /* The panels are the followed player's, as the classic view shows them. */
  lvEmbedClassicPanels(run->followSlot);
  if (!lvEmbedClassicDraw(run->hudTarget, run->ownSlot)) {
    snprintf(err, errLen, "cannot draw the game's panels");
    SDL_DestroySurface(view);
    return NULL;
  }
  classic = dirReadTarget(run, run->hudTarget, "the classic window of the game's panels", err,
                          errLen);
  if (classic == NULL) {
    SDL_DestroySurface(view);
    return NULL;
  }
  dst = dirPicOf(view);
  src = dirPicOf(classic);
  ok = lvDirPixHud(&dst, &src, run->hudZoom, &run->hudLay, alpha);
  SDL_DestroySurface(classic);
  if (!ok) {
    snprintf(err, errLen, "out of memory laying the game's panels");
    SDL_DestroySurface(view);
    return NULL;
  }
  return view;
}

/* The map's picture with the game's panels on it, and the scenario's panel
 * (the panel line) over both, as the game draws its panel window over them.
 * The picture goes back to the map's target for the panel to be drawn on,
 * and is read back. view is taken either way. NULL with err written. */
static SDL_Surface *panelOver(DirRun *run, SDL_Surface *view, char *err, size_t errLen) {
  float dst[4] = {0.0f, 0.0f, (float)run->file->width, (float)run->file->height};
  SDL_Texture *tex;

  tex = SDL_CreateTextureFromSurface(run->renderer, view);
  SDL_DestroySurface(view);
  if (tex == NULL) {
    snprintf(err, errLen, "cannot lay the scenario's panel over the map: %s", SDL_GetError());
    return NULL;
  }
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
  SDL_SetRenderTarget(run->renderer, run->target);
  SDL_RenderTexture(run->renderer, tex, NULL, NULL);
  lvEmbedDrawPanelsFor(run->followSlot, dst);
  SDL_SetRenderTarget(run->renderer, NULL);
  SDL_DestroyTexture(tex);
  return dirReadTarget(run, run->target, "the map", err, errLen);
}

/* The view a shot is drawn in: a shot with a change is drawn by the map's
 * view, which draws the 3D view too. NULL for a card. */
static const DirView *dirViewOf(const LvDirShot *shot) {
  if (shot->view == LV_DIR_VIEW_CLASSIC) return &s_classicView;
  if (shot->changeCount > 0) return &s_mapView;
  if (shot->view == LV_DIR_VIEW_3D) return &s_view3d;
  if (shot->view == LV_DIR_VIEW_MAP) return &s_mapView;
  return NULL;
}

static const char *dirViewName(int view) {
  switch (view) {
  case LV_DIR_VIEW_MAP: return "map";
  case LV_DIR_VIEW_3D:  return "3D";
  default:              return "classic";
  }
}

/* ------------------------------------------------------------------ */
/* A shot                                                              */
/* ------------------------------------------------------------------ */

/* Plays the recording from where it stands to warmMs, the shot's warm-up's
 * start, moving the newswire on after every entry. False with err written
 * when the recording ends first. */
static bool dirPlayNewswire(const LvDirShot *shot, uint32_t warmMs, char *err, size_t errLen) {
  while (lvEmbedNowMs() < warmMs) {
    if (!dirStep()) {
      snprintf(err, errLen, "the recording ended before %.2f s", shot->fromMs / 1000.0);
      return false;
    }
    lvEmbedClassicTick();
  }
  return true;
}

/* The shot's view taken down, and the game's panels and the scenario's with
 * it. */
static void dirEndView(DirRun *run, const DirView *view) {
  view->end(run);
  hudEnd(run);
  lvEmbedSetShowPanels(false);
}

static void dirSayDone(const DirRun *run, int frames, Uint64 started, Uint64 drawn,
                       Uint64 written) {
  double freq = (double)SDL_GetPerformanceFrequency();
  double total = (double)(SDL_GetPerformanceCounter() - started) / freq;

  if (run->quiet) return;
  fprintf(stderr, "  %d pictures in %.2f s: %.1f ms a picture (%.1f drawing, %.1f making, "
                  "%.1f %s)\n",
          frames, total, frames > 0 ? total * 1000.0 / frames : 0.0,
          frames > 0 ? (double)(drawn > run->dressed ? drawn - run->dressed : 0) * 1000.0 /
                           freq / frames
                     : 0.0,
          frames > 0 ? (double)run->dressed * 1000.0 / freq / frames : 0.0,
          frames > 0 ? (double)written * 1000.0 / freq / frames : 0.0,
          run->pipe != NULL ? "sending" : "writing");
}

/* Draw one shot. False with err written on a fault. */
static bool dirShootPictures(DirRun *run, int index, char *err, size_t errLen) {
  const LvDirector *d = run->file;
  const LvDirShot *shot = &d->shots[index];
  const DirView *view = dirViewOf(shot);
  uint32_t warmMs = (shot->fromMs > shot->warmupMs) ? shot->fromMs - shot->warmupMs : 0;
  int frames = lvDirFrameCount(shot, d->rate);
  int frame, slot;
  Uint64 started, drawn = 0, written = 0;
  bool ok = true, hud;

  run->dressed = 0;
  if (!dirDressBegin(run, shot, err, errLen)) return false;
  if (shot->view == LV_DIR_VIEW_CARD) {
    /* No recording: the card's picture, its text at each moment. */
    started = SDL_GetPerformanceCounter();
    for (frame = 0; frame < frames && ok; frame++) {
      Uint64 t0 = SDL_GetPerformanceCounter();
      SDL_Surface *pic = dirDress(run, shot, NULL, frame, frames, err, errLen);
      Uint64 t1 = SDL_GetPerformanceCounter();
      run->dressed += t1 - t0;
      if (pic == NULL) {
        ok = false;
        break;
      }
      ok = dirPutPicture(run, index, frame, &pic, err, errLen);
      written += SDL_GetPerformanceCounter() - t1;
      dirSayProgress(run);
    }
    if (ok) dirSayDone(run, frames, started, run->dressed, written);
    return ok;
  }

  if (!dirUseSkin(run, index, err, errLen)) return false;
  /* The scenario's panel is drawn only in a shot with its panel line on. */
  lvEmbedSetShowPanels(shot->panel);

  /* Who is followed is settled at FROM, then the warm-up is played up to it
     from its own start. */
  lvEmbedSeekToTime(shot->fromMs);
  slot = dirFollowSlot(shot, err, errLen);
  if (slot < 0) return false;
  {
    char name[64];
    if (!lvEmbedPlayerName(slot, name, sizeof(name)) && !run->quiet) {
      fprintf(stderr, "  note: player %d is not in the game at %.2f s; the view stays put "
                      "until they are\n", slot, shot->fromMs / 1000.0);
    }
  }
  run->followSlot = slot;
  run->shot = shot;
  run->shotIndex = index;
  switch (shot->own) {
    case LV_DIR_OWN_FOLLOW: run->ownSlot = slot; break;
    case LV_DIR_OWN_SLOT:   run->ownSlot = shot->ownSlot; break;
    case LV_DIR_OWN_NAME:
      run->ownSlot = dirNamedSlot(shot->ownName, shot->fromMs, err, errLen);
      if (run->ownSlot < 0) return false;
      break;
    default:                run->ownSlot = -1; break;
  }
  /* The 3D view's own player, and its camera. */
  run->own3dSlot = (shot->own3d > 0) ? shot->own3d - 1 : run->ownSlot;
  if (lvDirShotHas3d(shot) && !view3dPlay(run, shot, slot, err, errLen)) return false;
  if ((view == &s_mapView || (view == &s_classicView && shot->mapCamCount > 0)) &&
      !mapPlay(run, shot, err, errLen)) {
    return false;
  }

  /* The newswire as it stands after a seek is the seek's, which depends on
     where playback was before it: it starts empty at the recording's start
     instead, and is moved on with the recording from there, so at FROM it
     is part way through what the lines before have given it. The game's
     panels show a newswire too: theirs is set up and moved on to the
     warm-up's start before the map's view is, so the view starts where it
     would without them. */
  hud = hudWanted(run, shot, view);
  lvEmbedSeekToTime((view->newswire || hud) ? 0 : warmMs);
  lvEmbedNewswireRestart();
  if (hud && (!hudBegin(run, err, errLen) || !dirPlayNewswire(shot, warmMs, err, errLen))) {
    hudEnd(run);
    return false;
  }

  if (!view->begin(run, shot, err, errLen)) {
    dirEndView(run, view);
    return false;
  }
  if (view->newswire && !dirPlayNewswire(shot, warmMs, err, errLen)) {
    dirEndView(run, view);
    return false;
  }
  if (view->warm != NULL) view->warm(run);

  while (lvEmbedNowMs() < shot->fromMs) {
    if (!dirStep()) {
      snprintf(err, errLen, "the recording ended before %.2f s", shot->fromMs / 1000.0);
      dirEndView(run, view);
      return false;
    }
    if (!view->tick(run, err, errLen)) {
      dirEndView(run, view);
      return false;
    }
  }
  started = SDL_GetPerformanceCounter();
  for (frame = 0; frame < frames && ok; frame++) {
    uint32_t want;
    SDL_Surface *pixels, *pic;
    Uint64 t0, t1, tm;

    if (view->exact) {
      run->momentUs = (uint64_t)shot->fromMs * 1000u + lvDirFrameMicros(frame, d->rate);
      want = (uint32_t)(run->momentUs / (1000u * LV_DIR_TICK_MS)) * LV_DIR_TICK_MS;
    } else {
      want = shot->fromMs + lvDirFrameEntry(frame, d->rate) * LV_DIR_TICK_MS;
      run->momentUs = (uint64_t)want * 1000u;
    }
    t0 = SDL_GetPerformanceCounter();
    while (lvEmbedNowMs() < want) {
      if (!dirStep()) {
        snprintf(err, errLen, "the recording ended at %.2f s, before the shot's end",
                 lvEmbedNowMs() / 1000.0);
        ok = false;
        break;
      }
      if (!view->tick(run, err, errLen)) {
        ok = false;
        break;
      }
    }
    if (!ok) break;

    pixels = view->draw(run, err, errLen);
    if (pixels != NULL && run->hudOn) {
      Uint64 h0 = SDL_GetPerformanceCounter();
      pixels = hudOver(run, pixels, err, errLen);
      run->hudTicks += SDL_GetPerformanceCounter() - h0;
      if (pixels != NULL && shot->panel) pixels = panelOver(run, pixels, err, errLen);
    }
    t1 = SDL_GetPerformanceCounter();
    if (pixels == NULL) {
      ok = false;
      break;
    }
    /* A shot with nothing laid over it is the view as it comes. */
    pic = lvDirShotDressed(shot) ? dirDress(run, shot, pixels, frame, frames, err, errLen)
                                 : dirMakePicture(d, NULL, pixels, err, errLen);
    tm = SDL_GetPerformanceCounter();
    SDL_DestroySurface(pixels);
    run->dressed += tm - t1;
    if (pic == NULL) {
      ok = false;
      break;
    }
    ok = dirPutPicture(run, index, frame, &pic, err, errLen);
    dirSayProgress(run);
    drawn += tm - t0;
    written += SDL_GetPerformanceCounter() - tm;
  }
  if (ok && run->hudOn && !run->quiet) {
    double freq = (double)SDL_GetPerformanceFrequency();
    fprintf(stderr, "  the game's panels: %.1f ms a picture of the drawing\n",
            frames > 0 ? (double)run->hudTicks * 1000.0 / freq / frames : 0.0);
  }
  dirEndView(run, view);
  if (ok) dirSayDone(run, frames, started, drawn, written);
  return ok;
}
/* The words of the ffmpeg command, then the rest of args (ending in NULL)
 * into all, which holds max. False when they do not fit. */
static bool dirFfmpegArgs(const DirRun *run, const char *const *rest, const char **all,
                          int max) {
  int n = 0, i;
  for (i = 0; i < run->ffmpegWords; i++) {
    if (n + 1 >= max) return false;
    all[n++] = run->ffmpeg[i];
  }
  for (i = 0; rest[i] != NULL; i++) {
    if (n + 1 >= max) return false;
    all[n++] = rest[i];
  }
  all[n] = NULL;
  return true;
}

static void dirPrintArgs(const char *what, const char *const *args) {
  int i;
  fprintf(stderr, "%s", what);
  for (i = 0; args[i] != NULL; i++) {
    fprintf(stderr, strpbrk(args[i], " \"'%") != NULL ? " \"%s\"" : " %s", args[i]);
  }
  fprintf(stderr, "\n");
}

/* The file name at the end of a whole path, and its folder. */
static const char *dirNameOf(const char *path) {
  const char *slash = strrchr(path, '/');
  const char *back = strrchr(path, '\\');
  if (back != NULL && (slash == NULL || back > slash)) slash = back;
  return slash != NULL ? slash + 1 : path;
}
/* Runs args in folder (NULL for this program's own), its output shown or
 * not, waiting at most limitMs for it; its exit code, -1 when it could not
 * start or did not end in time. */
static int dirRunProgram(const char *const *args, const char *folder, bool quiet,
                         Uint32 limitMs) {
  SDL_Process *proc = wbvProgramStart(args, folder, false, !quiet);
  int code = -1;

  if (proc == NULL) return -1;
  if (!wbvProgramWait(proc, limitMs, "ffmpeg", &code)) code = -1;
  SDL_DestroyProcess(proc);
  return code;
}

static bool dirFfmpegThere(const DirRun *run) {
  const char *rest[] = {"-hide_banner", "-version", NULL};
  const char *args[LV_DIR_COMMAND_WORDS_MAX + 4];
  return dirFfmpegArgs(run, rest, args, (int)(sizeof(args) / sizeof(args[0]))) &&
         dirRunProgram(args, NULL, true, WBV_PIPE_LIMIT_MS) == 0;
}

/* ffmpeg makes the sequence into the MP4, run in the sequence's folder with
 * the pictures and the video named from there, so an ffmpeg on the other side
 * of wsl.exe finds them. */
static bool dirMakeVideo(DirRun *run) {
  const LvDirector *d = run->file;
  char pattern[LV_DIR_PATH_MAX * 2];
  char video[LV_DIR_PATH_MAX];
  char rate[16], crf[16], count[16];
  const char *args[LV_DIR_COMMAND_WORDS_MAX + 32];
  const char *p;
  size_t o = 0;
  int n = 0, i, code;

  /* {frame} as ffmpeg's %05d, a % of the name as %%. */
  for (p = run->seqName; *p != '\0' && o + 6 < sizeof(pattern); p++) {
    if (strncmp(p, "{frame}", 7) == 0) {
      memcpy(pattern + o, "%05d", 4);
      o += 4;
      p += 6;
    } else if (*p == '%') {
      pattern[o++] = '%';
      pattern[o++] = '%';
    } else {
      pattern[o++] = *p;
    }
  }
  pattern[o] = '\0';
  if (!lvDirRelativePath(run->seqFolder, run->videoPath, video, sizeof(video))) {
    /* Another drive: named whole, which an ffmpeg through wsl.exe cannot
       write. */
    snprintf(video, sizeof(video), "%s", run->videoPath);
  }
  if (video[0] == '-' || pattern[0] == '-') {
    /* ffmpeg reads such a name as an option. */
    fprintf(stderr, "WbvRender: a video's or a sequence's file name cannot start with -\n");
    return false;
  }
  snprintf(rate, sizeof(rate), "%d", d->rate);
  snprintf(crf, sizeof(crf), "%d", d->videoCrf);
  snprintf(count, sizeof(count), "%d", run->seqTotal);
  for (i = 0; i < run->ffmpegWords; i++) args[n++] = run->ffmpeg[i];
  args[n++] = "-y";
  args[n++] = "-hide_banner";
  args[n++] = "-loglevel";
  args[n++] = "error";
  args[n++] = "-framerate";
  args[n++] = rate;
  args[n++] = "-start_number";
  args[n++] = "0";
  args[n++] = "-i";
  args[n++] = pattern;
  args[n++] = "-frames:v";
  args[n++] = count;
  args[n++] = "-c:v";
  args[n++] = "libx264";
  args[n++] = "-preset";
  args[n++] = "slow";
  args[n++] = "-crf";
  args[n++] = crf;
  args[n++] = "-pix_fmt";
  args[n++] = "yuv420p";
  args[n++] = "-r";
  args[n++] = rate;
  args[n++] = "-movflags";
  args[n++] = "+faststart";
  args[n++] = video;
  args[n] = NULL;
  fprintf(stderr, "video (in %s):", run->seqFolder);
  for (i = 0; i < n; i++) {
    fprintf(stderr, strpbrk(args[i], " \"'%") != NULL ? " \"%s\"" : " %s", args[i]);
  }
  fprintf(stderr, "\n");
  code = dirRunProgram(args, run->seqFolder, false, DIR_SEQUENCE_VIDEO_LIMIT_MS);
  if (code != 0) {
    fprintf(stderr, "WbvRender: ffmpeg %s (exit %d); the pictures are kept\n",
            code < 0 ? "did not start" : "failed", code);
    return false;
  }
  fprintf(stderr, "  video %s: %d pictures, %.2f s\n", run->videoPath, run->seqTotal,
         (double)run->seqTotal / d->rate);
  if (!d->videoKeepFrames) {
    char path[LV_DIR_PATH_MAX];
    for (i = 0; i < run->seqTotal; i++) {
      if (lvDirFramePath(run->seqPattern, "", i, path, sizeof(path))) SDL_RemovePath(path);
    }
    fprintf(stderr, "  the sequence's pictures are deleted (videoframes delete)\n");
  }
  return true;
}

/* ffmpeg joins the shots' videos end to end, as they are, into the joined
 * video, through its concat reader: a list of the shots' files written next
 * to the joined video, each named from there, and ffmpeg run in that folder,
 * so an ffmpeg on the other side of wsl.exe finds them. */
static bool dirJoinVideos(DirRun *run) {
  const LvDirector *d = run->file;
  char folder[LV_DIR_PATH_MAX];
  char list[LV_DIR_PATH_MAX];
  char rel[LV_DIR_PATH_MAX];
  const char *args[LV_DIR_COMMAND_WORDS_MAX + 24];
  SDL_IOStream *io;
  Uint64 t0 = SDL_GetPerformanceCounter();
  int i, shots = 0, code;
  bool ok = true;

  dirFolderOf(run->joinPath, folder, sizeof(folder));
  if (snprintf(list, sizeof(list), "%s.txt", run->joinPath) >= (int)sizeof(list)) {
    fprintf(stderr, "WbvRender: the join list's path is too long\n");
    return false;
  }
  if (dirNameOf(run->joinPath)[0] == '-') {
    /* ffmpeg reads such a name as an option. */
    fprintf(stderr, "WbvRender: the join's file name cannot start with -\n");
    return false;
  }
  io = SDL_IOFromFile(list, "wb");
  if (io == NULL) {
    fprintf(stderr, "WbvRender: cannot write %s: %s\n", list, SDL_GetError());
    return false;
  }
  for (i = 0; i < d->shotCount && ok; i++) {
    if (run->skip[i]) continue;
    if (!lvDirRelativePath(folder, run->shotVideo[i], rel, sizeof(rel))) {
      /* Another drive: named whole, which an ffmpeg through wsl.exe cannot
         read. */
      snprintf(rel, sizeof(rel), "%s", run->shotVideo[i]);
    }
    if (strchr(rel, '\'') != NULL) {
      fprintf(stderr, "WbvRender: the join list cannot name %s (it has a ' in it)\n", rel);
      ok = false;
      break;
    }
    ok = SDL_IOprintf(io, "file '%s'\n", rel) > 0;
    shots++;
  }
  if (!SDL_CloseIO(io) || !ok) {
    fprintf(stderr, "WbvRender: cannot write %s\n", list);
    return false;
  }
  {
    const char *rest[] = {"-y", "-hide_banner", "-loglevel", "error", "-nostats",
                          "-f", "concat", "-safe", "0", "-i", dirNameOf(list),
                          "-c", "copy", "-movflags", "+faststart",
                          dirNameOf(run->joinPath), NULL};
    SDL_Process *proc;
    if (!dirFfmpegArgs(run, rest, args, (int)(sizeof(args) / sizeof(args[0])))) {
      fprintf(stderr, "WbvRender: the ffmpeg command has too many words\n");
      return false;
    }
    dirPrintArgs("join:", args);
    proc = wbvProgramStart(args, folder, false, true);
    code = -1;
    if (proc != NULL) {
      if (!wbvProgramWait(proc, WBV_PROGRAM_END_LIMIT_MS, "ffmpeg", &code)) code = -1;
      SDL_DestroyProcess(proc);
    }
  }
  if (code != 0) {
    fprintf(stderr, "WbvRender: ffmpeg %s joining the shots (exit %d); the shots' videos "
                    "are kept\n", code < 0 ? "did not start" : "failed", code);
    return false;
  }
  fprintf(stderr, "  joined %d shots with hard cuts into %s in %.2f s\n", shots, run->joinPath,
         (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency());
  return true;
}

/* Starts the shot's ffmpeg, which reads its pictures as raw RGB24 and writes
 * the shot's video. */
static bool dirPipeBegin(DirRun *run, int index, char *err, size_t errLen) {
  const LvDirector *d = run->file;

  if (!run->quiet) {
    dirPrintArgs("  ffmpeg:", run->ffmpeg);
  }
  run->pipe = wbvOutFfmpeg(run->ffmpeg, run->shotVideo[index], d->width, d->height, d->rate,
                           d->videoCrf, d->videoPreset, err, errLen);
  return run->pipe != NULL;
}

/* Ends the shot's ffmpeg and checks that it made the video. */
static bool dirPipeEnd(DirRun *run, int index, bool drawn, char *err, size_t errLen) {
  const LvDirShot *shot = &run->file->shots[index];
  int frames = lvDirFrameCount(shot, run->file->rate);
  Uint64 t0 = SDL_GetPerformanceCounter();
  char closeErr[1024];
  bool closed = wbvOutClose(run->pipe, closeErr, sizeof(closeErr));
  double finish;

  run->pipe = NULL;
  finish = (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
  if (!drawn) return false;
  if (!closed) {
    snprintf(err, errLen, "%s", closeErr);
    return false;
  }
  if (!run->quiet) {
    fprintf(stderr, "  video %s: %d pictures, ffmpeg done %.2f s after the last\n",
            run->shotVideo[index], frames, finish);
  }
  return true;
}

static bool dirShoot(DirRun *run, int index, char *err, size_t errLen) {
  bool ok;
  if (run->pipeShots && !dirPipeBegin(run, index, err, errLen)) return false;
  ok = dirShootPictures(run, index, err, errLen);
  dirDressEnd(run);
  if (run->pipeShots) ok = dirPipeEnd(run, index, ok, err, errLen);
  return ok;
}

/* ------------------------------------------------------------------ */
/* The run                                                             */
/* ------------------------------------------------------------------ */

/* Everything a run needs, found before anything is drawn: each shot's
 * recording, skin, font and pictures, and the folders the pictures go in.
 * A 3d shot or a shot with a change in a run with no graphics device stops
 * the run, or with skipUnbuilt is left out. */
static bool dirCheckBefore(DirRun *run, bool skipUnbuilt, const char *filePath) {
  LvDirector *d = run->file;
  char err[1024];
  int i, drawnShots = 0;

  for (i = 0; i < d->shotCount; i++) {
    const LvDirShot *shot = &d->shots[i];
    if (shot->view == LV_DIR_VIEW_CARD) continue;
    run->wantsRecording = true;
    if (!dirResolve(run, lvDirShotLog(d, shot), run->shotLog[i], sizeof(run->shotLog[i])) ||
        !SDL_GetPathInfo(run->shotLog[i], NULL)) {
      fprintf(stderr, "WbvRender: %s: line %d: shot %s: no recording at %s\n", filePath,
              shot->line, shot->name, run->shotLog[i]);
      return false;
    }
  }
  if (!dirResolve(run, d->out, run->outPattern, sizeof(run->outPattern))) {
    fprintf(stderr, "WbvRender: %s: the out pattern is too long\n", filePath);
    return false;
  }
  /* The whole run as one sequence, for itself or for the video. */
  run->writeSequence = d->sequence[0] != '\0' || run->videoPath[0] != '\0';
  run->writeShots = !(d->sequence[0] != '\0' && !d->hasOut) && d->shotVideo[0] == '\0';
  run->pipeShots = d->shotVideo[0] != '\0';
  if (run->pipeShots) {
    char resolved[LV_DIR_PATH_MAX];
    char folder[LV_DIR_PATH_MAX];
    for (i = 0; i < d->shotCount; i++) {
      if (!lvDirFramePath(d->shotVideo, d->shots[i].name, 0, resolved, sizeof(resolved)) ||
          !dirResolve(run, resolved, err, sizeof(err)) ||
          !dirWholePath(err, run->shotVideo[i], sizeof(run->shotVideo[i]))) {
        fprintf(stderr, "WbvRender: %s: shot %s: the video's path is too long\n", filePath,
                d->shots[i].name);
        return false;
      }
      if (wbvRenderFolderOf(run->shotVideo[i], folder, sizeof(folder)) &&
          !SDL_CreateDirectory(folder)) {
        fprintf(stderr, "WbvRender: %s: cannot make the folder %s: %s\n", filePath, folder,
                SDL_GetError());
        return false;
      }
    }
    if (d->join[0] != '\0') {
      if (!dirResolve(run, d->join, err, sizeof(err)) ||
          !dirWholePath(err, run->joinPath, sizeof(run->joinPath))) {
        fprintf(stderr, "WbvRender: %s: the joined video's path is too long\n", filePath);
        return false;
      }
      if (wbvRenderFolderOf(run->joinPath, folder, sizeof(folder)) &&
          !SDL_CreateDirectory(folder)) {
        fprintf(stderr, "WbvRender: %s: cannot make the folder %s: %s\n", filePath, folder,
                SDL_GetError());
        return false;
      }
    }
  }
  if (run->writeSequence) {
    char first[LV_DIR_PATH_MAX];
    char folder[LV_DIR_PATH_MAX];
    if (d->fitExact) {
      fprintf(stderr, "WbvRender: %s: a sequence or a video needs fit centre\n", filePath);
      return false;
    }
    if (!dirResolve(run, d->sequence[0] != '\0' ? d->sequence : LV_DIR_DEFAULT_SEQUENCE,
                    run->seqPattern, sizeof(run->seqPattern)) ||
        !lvDirFramePath(run->seqPattern, "", 0, first, sizeof(first))) {
      fprintf(stderr, "WbvRender: %s: the sequence pattern is too long\n", filePath);
      return false;
    }
    if (wbvRenderFolderOf(first, folder, sizeof(folder)) && !SDL_CreateDirectory(folder)) {
      fprintf(stderr, "WbvRender: %s: cannot make the folder %s: %s\n", filePath, folder,
              SDL_GetError());
      return false;
    }
    if (!dirSplitSequence(run)) {
      fprintf(stderr, "WbvRender: %s: the sequence pattern is too long\n", filePath);
      return false;
    }
  }
  if (run->videoPath[0] != '\0') {
    /* Made whole, so it can be named from the sequence's folder, where
       ffmpeg is run; its folder made here, before anything is drawn. */
    char whole[LV_DIR_PATH_MAX];
    char folder[LV_DIR_PATH_MAX];
    if (!dirWholePath(run->videoPath, whole, sizeof(whole))) {
      fprintf(stderr, "WbvRender: %s: the video's path is too long\n", filePath);
      return false;
    }
    snprintf(run->videoPath, sizeof(run->videoPath), "%s", whole);
    if (wbvRenderFolderOf(run->videoPath, folder, sizeof(folder)) &&
        !SDL_CreateDirectory(folder)) {
      fprintf(stderr, "WbvRender: %s: cannot make the video's folder %s: %s\n", filePath,
              folder, SDL_GetError());
      return false;
    }
  }
  for (i = 0; i < d->shotCount; i++) {
    const LvDirShot *shot = &d->shots[i];
    char first[LV_DIR_PATH_MAX];
    char folder[LV_DIR_PATH_MAX];

    if (lvDirShotHas3d(shot) && run->device == NULL) {
      const char *what = shot->changeCount > 0
                             ? "a shot with a change between the map and 3D"
                             : "a 3d shot";
      const char *why = run->noGpuWhy[0] != '\0' ? run->noGpuWhy : "none could be made";
      if (!skipUnbuilt) {
        fprintf(stderr, "WbvRender: %s: line %d: shot %s: %s needs a graphics device, and "
                        "there is none: %s (-script-skip-unbuilt leaves such shots out)\n",
                filePath, shot->line, shot->name, what, why);
        return false;
      }
      fprintf(stderr, "warning: line %d: shot %s left out: %s needs a graphics device, and "
                      "there is none: %s\n", shot->line, shot->name, what, why);
      run->skip[i] = true;
      continue;
    }
    if (shot->view != LV_DIR_VIEW_CARD) {
      const char *skin;
      run->twoSkins[i] = lvDirShotTwoSkins(shot);
      skin = (lvDirShotHas3d(shot) && shot->skin3d[0] != '\0' && !run->twoSkins[i])
                 ? shot->skin3d : shot->skin;
      if (!dirFindSkin(run, i, skin, err, sizeof(err))) {
        fprintf(stderr, "WbvRender: %s: line %d: shot %s: %s\n", filePath, shot->line,
                shot->name, err);
        return false;
      }
      /* The 3D view is always given its skin by its folder or archive, so
         shots one after another in the same skin keep its models, which
         making the shot's skin the active one again would not. */
      if (lvDirShotHas3d(shot) &&
          !dirFindSkinAs(run, run->twoSkins[i] ? shot->skin3d : skin, run->skin3dId[i],
                         run->skin3dPath[i], true, err, sizeof(err))) {
        fprintf(stderr, "WbvRender: %s: line %d: shot %s: %s\n", filePath, shot->line,
                shot->name, err);
        return false;
      }
    }
    /* The font and the images are there, before anything is drawn. */
    {
      int j;
      if (shot->textCount > 0 && !dirFontPath(run, shot, first, sizeof(first))) {
        fprintf(stderr, "WbvRender: %s: line %d: shot %s: no font at %s\n", filePath,
                shot->text[0].line, shot->name,
                shot->style.font[0] != '\0' ? shot->style.font : DIR_DEFAULT_FONT);
        return false;
      }
      for (j = 0; j < shot->imageCount; j++) {
        if (!dirFindFile(run, shot->image[j].path, first, sizeof(first))) {
          fprintf(stderr, "WbvRender: %s: line %d: no picture at %s\n", filePath,
                  shot->image[j].line, shot->image[j].path);
          return false;
        }
      }
    }
    if (!lvDirFramePath(run->outPattern, shot->name, 0, first, sizeof(first))) {
      fprintf(stderr, "WbvRender: %s: shot %s: the picture's file name is too long\n",
              filePath, shot->name);
      return false;
    }
    if (run->writeShots && wbvRenderFolderOf(first, folder, sizeof(folder)) &&
        !SDL_CreateDirectory(folder)) {
      fprintf(stderr, "WbvRender: %s: shot %s: cannot make the folder %s: %s\n",
              filePath, shot->name, folder, SDL_GetError());
      return false;
    }
    drawnShots++;
  }
  if (drawnShots == 0) {
    fprintf(stderr, "WbvRender: %s: no shot is left to draw\n", filePath);
    return false;
  }
  /* With shots left out a cross-fade goes into the next shot drawn, which is
     checked again here. */
  if (!lvDirCheckFades(d, run->skip, err, sizeof(err))) {
    fprintf(stderr, "WbvRender: %s: %s\n", filePath, err);
    return false;
  }
  if (run->writeSequence) {
    run->seqTotal = lvDirSequencePlan(d, run->skip, run->seqStart);
  }
  return true;
}

bool wbvRenderScriptDummyVideo(void) {
  const char *driver;

  /* Over an environment's SDL_VIDEO_DRIVER as well: this is the driver that
     opens no window on any machine. */
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
  SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    fprintf(stderr, "WbvRender: SDL_Init failed on the dummy video driver: %s\n",
            SDL_GetError());
    return false;
  }
  driver = SDL_GetCurrentVideoDriver();
  if (driver == NULL || strcmp(driver, "dummy") != 0) {
    fprintf(stderr, "WbvRender: the dummy video driver is not available (got %s)\n",
            driver != NULL ? driver : "none");
    return false;
  }
  return true;
}

/* The graphics device a run with the 3D view draws through, made on the
 * video driver main() chose for it. None (run->device NULL, the reason in
 * run->noGpuWhy) where SDL's video for it did not start (whyNot) or no
 * device can be made on it; for the latter SDL's video is started again on
 * the dummy driver, for the software renderer a run without the 3D view
 * uses. False only when that does not start. */
static bool dirGpuUp(DirRun *run, const char *whyNot) {
  if (!run->gpuVideo) {
    snprintf(run->noGpuWhy, sizeof(run->noGpuWhy), "%s",
             whyNot != NULL ? whyNot
                            : "the script was not read as one with the 3D view before "
                              "SDL's video was started");
    return true;
  }
  run->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                                        SDL_GPU_SHADERFORMAT_MSL,
                                    false, NULL);
  if (run->device == NULL) {
    snprintf(run->noGpuWhy, sizeof(run->noGpuWhy), "no graphics device could be made: %s",
             SDL_GetError());
    run->gpuVideo = false;
    if (!run->quiet) {
      fprintf(stderr, "note: %s; the run goes on with the software renderer\n",
              run->noGpuWhy);
    }
    return wbvRenderScriptDummyVideo();
  }
  if (!run->quiet) {
    fprintf(stderr, "  graphics %s on %s\n", SDL_GetGPUDeviceDriver(run->device),
            SDL_GetStringProperty(SDL_GetGPUDeviceProperties(run->device),
                                  SDL_PROP_GPU_DEVICE_NAME_STRING, "an unnamed device"));
  }
  /* The file alone says how a 3d shot looks: not a skin or a quality the
     environment would put in place of every other. */
  {
    static const char *const owned[] = {"WINBOLO_DEBUG_SKIN3D", "WINBOLO_SCENE3D_QUALITY"};
    size_t i;
    for (i = 0; i < sizeof(owned) / sizeof(owned[0]); i++) {
      if (SDL_getenv(owned[i]) != NULL) {
        fprintf(stderr, "note: %s is not used by a script, and is left out\n", owned[i]);
        SDL_unsetenv_unsafe(owned[i]);
      }
    }
  }
  return true;
}

bool wbvRenderScriptWantsGpu(const char *path) {
  LvDirector *d;
  void *text;
  size_t textLen = 0;
  char err[256];
  bool wants = false;

  text = SDL_LoadFile(path, &textLen);
  if (text == NULL) return false;
  d = (LvDirector *)calloc(1, sizeof(LvDirector));
  if (d != NULL && lvDirParse((const char *)text, textLen, d, err, sizeof(err))) {
    wants = lvDirNeedsGpu(d, NULL);
  }
  free(d);
  SDL_free(text);
  return wants;
}

/* Reads and checks the script, ffmpeg and the video's path. False with the
 * fault printed. */
static bool dirReadScript(DirRun *run, const WbvScriptArgs *args) {
  const char *filePath = args->script;
  void *text;
  size_t textLen = 0;
  char err[1024];

  text = SDL_LoadFile(filePath, &textLen);
  if (text == NULL) {
    fprintf(stderr, "WbvRender: cannot read %s: %s\n", filePath, SDL_GetError());
    return false;
  }
  if (!lvDirParse((const char *)text, textLen, run->file, err, sizeof(err))) {
    fprintf(stderr, "WbvRender: %s: %s\n", filePath, err);
    SDL_free(text);
    return false;
  }
  SDL_free(text);
  dirFolderOf(filePath, run->folder, sizeof(run->folder));

  /* How ffmpeg is run: WINBOLO_FFMPEG, else the file's ffmpeg line, else
     ffmpeg itself. */
  {
    const char *env = SDL_getenv("WINBOLO_FFMPEG");
    const char *line = (env != NULL && env[0] != '\0') ? env
                       : run->file->ffmpeg[0] != '\0' ? run->file->ffmpeg
                                                       : LV_DIR_DEFAULT_FFMPEG;
    snprintf(run->ffmpegLine, sizeof(run->ffmpegLine), "%s", line);
    run->ffmpegWords = lvDirCommandWords(run->ffmpegLine, run->ffmpegBuf,
                                         sizeof(run->ffmpegBuf), run->ffmpeg,
                                         LV_DIR_COMMAND_WORDS_MAX);
    if (run->ffmpegWords < 1) {
      fprintf(stderr, "WbvRender: %s: the ffmpeg command \"%s\"%s cannot be read\n",
              filePath, run->ffmpegLine, (env != NULL && env[0] != '\0')
                                             ? " (from WINBOLO_FFMPEG)" : "");
      return false;
    }
  }

  /* The video: the command line's (from where WbvRender was started), else
     the file's (from its folder). ffmpeg is looked for before any drawing. */
  if (args->video != NULL) {
    snprintf(run->videoPath, sizeof(run->videoPath), "%s", args->video);
  } else if (run->file->video[0] != '\0' &&
             !dirResolve(run, run->file->video, run->videoPath, sizeof(run->videoPath))) {
    fprintf(stderr, "WbvRender: %s: the video's path is too long\n", filePath);
    return false;
  }
  if (run->videoPath[0] != '\0' &&
      (run->file->width % 2 != 0 || run->file->height % 2 != 0)) {
    fprintf(stderr, "WbvRender: %s: a video needs an even width and height, not %dx%d\n",
            filePath, run->file->width, run->file->height);
    return false;
  }
  if (run->file->shotVideo[0] != '\0' && run->videoPath[0] != '\0') {
    fprintf(stderr, "WbvRender: %s: shotvideo writes no pictures for -video to make into "
                    "a video: use a join line\n", filePath);
    return false;
  }
  if ((run->videoPath[0] != '\0' || run->file->shotVideo[0] != '\0') &&
      !dirFfmpegThere(run)) {
    fprintf(stderr, "WbvRender: %s: a video is asked for, and ffmpeg could not be run as "
                    "\"%s\" (is it installed and on the PATH? The ffmpeg line or "
                    "WINBOLO_FFMPEG says how to run it)\n", filePath, run->ffmpegLine);
    return false;
  }
  if (lvDirNeedsGpu(run->file, NULL) && !dirGpuUp(run, args->gpuWhyNot)) return false;
  return dirCheckBefore(run, args->skipUnbuilt, filePath);
}

/* The notes on what a rate that does not divide the recording's entries
 * means for the pictures. */
static void dirSayRateNotes(const DirRun *run) {
  int i;

  if (run->quiet || lvDirRateExact(run->file->rate)) return;
  for (i = 0; i < run->file->shotCount; i++) {
    if (!run->skip[i] && run->file->shots[i].view == LV_DIR_VIEW_CLASSIC) {
      fprintf(stderr, "note: %d pictures a second does not divide the recording's %d "
                      "entries a second: each classic picture shows the entry nearest its "
                      "moment, so some entries show in two pictures or in none\n",
              run->file->rate, LV_DIR_ENTRIES_A_SECOND);
      break;
    }
  }
  for (i = 0; i < run->file->shotCount; i++) {
    if (!run->skip[i] && run->file->shots[i].view == LV_DIR_VIEW_MAP) {
      fprintf(stderr, "note: a map picture between two entries has the map's camera at its "
                      "own moment and the recording at the entry before it\n");
      break;
    }
  }
  if (lvDirNeedsGpu(run->file, run->skip)) {
    fprintf(stderr, "note: a 3d picture between two entries shows its own moment: the "
                    "camera, the clock and the effects there, and what moves eased towards "
                    "the entry before it\n");
  }
}

/* The reel's host: SDL's software renderer on a surface, and a window that
 * on the dummy driver is only a record in memory. For a run with the 3D view,
 * SDL's GPU renderer on the run's device, with no window of its own, and a
 * hidden window for the reel to borrow. */
static bool dirHostUp(DirRun *run) {
  const LvDirector *d = run->file;

  run->window = SDL_CreateWindow("WbvRender", d->width, d->height, SDL_WINDOW_HIDDEN);
  if (run->device != NULL) {
    if (run->window == NULL) {
      fprintf(stderr, "WbvRender: could not make the hidden window: %s\n", SDL_GetError());
      return false;
    }
    run->renderer = SDL_CreateGPURenderer(run->device, NULL);
    if (run->renderer == NULL) {
      fprintf(stderr, "WbvRender: could not make the GPU renderer: %s\n", SDL_GetError());
      return false;
    }
    return true;
  }
  run->canvas = SDL_CreateSurface(d->width, d->height, SDL_PIXELFORMAT_ARGB8888);
  if (run->window == NULL || run->canvas == NULL) {
    fprintf(stderr, "WbvRender: could not make the dummy window: %s\n", SDL_GetError());
    return false;
  }
  run->renderer = SDL_CreateSoftwareRenderer(run->canvas);
  if (run->renderer == NULL) {
    fprintf(stderr, "WbvRender: could not make the software renderer: %s\n",
            SDL_GetError());
    return false;
  }
  return true;
}

static void dirHostDown(DirRun *run) {
  lvEmbedClassicEnd();
  lvEmbedEndMapCamera();
  if (run->device != NULL) lvEmbed3dEnd();
  lvEmbedEnd();
  /* With the reel open or not: what the 3D views kept on the device goes
     before the device does. */
  if (run->device != NULL) lvEmbed3dDone(run->device);
  if (run->renderer != NULL) SDL_DestroyRenderer(run->renderer);
  if (run->canvas != NULL) SDL_DestroySurface(run->canvas);
  if (run->window != NULL) SDL_DestroyWindow(run->window);
  if (run->device != NULL) SDL_DestroyGPUDevice(run->device);
  run->renderer = NULL;
  run->canvas = NULL;
  run->window = NULL;
  run->device = NULL;
}

/* The frame writers for the shots' own pictures and the sequence's. */
static bool dirOutputsUp(DirRun *run) {
  char err[1024];

  if (run->writeShots) {
    run->shotOut = wbvOutPng(NULL, run->outPattern, DIR_FRAME_DIGITS, err, sizeof(err));
    if (run->shotOut == NULL) {
      fprintf(stderr, "WbvRender: %s\n", err);
      return false;
    }
  }
  if (run->writeSequence) {
    run->seqOut = wbvOutPng(NULL, run->seqPattern, DIR_FRAME_DIGITS, err, sizeof(err));
    if (run->seqOut == NULL) {
      fprintf(stderr, "WbvRender: %s\n", err);
      return false;
    }
  }
  return true;
}

int wbvRenderScriptMain(const WbvScriptArgs *args) {
  const char *filePath = args->script;
  DirRun *run;
  char err[1024];
  int i, result = 0;
  Uint64 runStart = SDL_GetPerformanceCounter();

  run = (DirRun *)calloc(1, sizeof(DirRun));
  if (run != NULL) run->file = (LvDirector *)calloc(1, sizeof(LvDirector));
  if (run == NULL || run->file == NULL) {
    fprintf(stderr, "WbvRender: out of memory\n");
    if (run != NULL) free(run);
    return 2;
  }
  run->quiet = args->quiet;
  run->gpuVideo = args->gpu;
  run->skipUnbuilt = args->skipUnbuilt;
  run->filePath = filePath;
  if (!dirReadScript(run, args)) {
    if (run->device != NULL) SDL_DestroyGPUDevice(run->device);
    free(run->file);
    free(run);
    return 2;
  }
  if (run->pipeShots && !run->quiet) {
    fprintf(stderr, "note: each shot's pictures go straight to ffmpeg (%s, crf %d, preset "
                    "%s), one video a shot; no picture files\n", run->ffmpegLine,
            run->file->videoCrf, run->file->videoPreset);
    for (i = 0; i < run->file->shotCount; i++) {
      const LvDirShot *shot = &run->file->shots[i];
      if (shot->crossFade > 0.0 && run->joinPath[0] != '\0') {
        fprintf(stderr, "note: line %d: shot %s's cross-fade into the next shot is a hard cut "
                        "in the joined video\n", shot->crossLine, shot->name);
      }
    }
  }
  dirSayRateNotes(run);
  if (!dirOutputsUp(run)) {
    result = 2;
    goto done;
  }


  if (!run->quiet) fprintf(stderr, "WbvRender: %s\n", filePath);
  if (run->wantsRecording) {
    if (!dirHostUp(run)) {
      result = 1;
      goto done;
    }
    lvEmbedSetErrorsToStderr(true);
    lv_windowSetHostRunsTicks(true);
    /* Each recording is opened in turn, in the order the shots first use
       them, so a shot outside its recording is found before anything is
       drawn. The last one opened stays open. */
    run->opening = true;
    for (i = 0; result == 0 && i < run->file->shotCount; i++) {
      int j;
      bool seen = false;
      uint32_t cur = 0, len = 0;
      if (run->skip[i] || run->file->shots[i].view == LV_DIR_VIEW_CARD) continue;
      for (j = 0; j < i && !seen; j++) {
        seen = !run->skip[j] && strcmp(run->shotLog[j], run->shotLog[i]) == 0;
      }
      if (seen) continue;
      if (!dirOpenRecording(run, run->shotLog[i])) {
        result = 2;
        break;
      }
      lvEmbedGetProgress(&cur, &len);
      if (!run->quiet) {
        fprintf(stderr, "  %.2f s long; pictures %s, %d a second\n", len / 1000.0,
                run->file->fitExact ? "the view's own size" : "centred", run->file->rate);
      }
      if (!dirCheckSpans(run, filePath)) result = 2;
    }
    run->opening = false;
  } else if (!run->quiet) {
    fprintf(stderr, "  cards only, no recording; pictures centred, %d a second\n",
            run->file->rate);
  }

  for (i = 0; result == 0 && i < run->file->shotCount; i++) {
    const LvDirShot *shot = &run->file->shots[i];
    if (run->skip[i]) continue;
    if (shot->view != LV_DIR_VIEW_CARD && !dirOpenRecording(run, run->shotLog[i])) {
      result = 1;
      break;
    }
    if (!run->quiet) {
      if (shot->view == LV_DIR_VIEW_CARD) {
        fprintf(stderr, "card %s: %.2f s at %dx%d\n", shot->name, shot->toMs / 1000.0,
                run->file->width, run->file->height);
      } else if (shot->changeCount > 0) {
        fprintf(stderr, "shot %s: %.2f to %.2f s, %s view at %dx%d with %d change%s to and "
                        "from the 3D view, skin %s%s%s\n", shot->name,
                shot->fromMs / 1000.0, shot->toMs / 1000.0, dirViewName(shot->view),
                run->file->width, run->file->height, shot->changeCount,
                shot->changeCount == 1 ? "" : "s",
                run->skinId[i][0] != '\0' ? run->skinId[i] : "default",
                run->twoSkins[i] ? ", 3D skin " : "",
                run->twoSkins[i] ? (run->skin3dId[i][0] != '\0' ? run->skin3dId[i] : "default")
                                 : "");
      } else if (shot->view == LV_DIR_VIEW_MAP) {
        fprintf(stderr, "shot %s: %.2f to %.2f s, map view at %dx%d, skin %s\n", shot->name,
                shot->fromMs / 1000.0, shot->toMs / 1000.0, run->file->width,
                run->file->height, run->skinId[i][0] != '\0' ? run->skinId[i] : "default");
      } else if (shot->view == LV_DIR_VIEW_3D) {
        static const char *const qualities[] = {"low", "medium", "high", "ultra"};
        fprintf(stderr, "shot %s: %.2f to %.2f s, 3D view at %dx%d, skin %s, quality %s\n",
                shot->name, shot->fromMs / 1000.0, shot->toMs / 1000.0, run->file->width,
                run->file->height, run->skinId[i][0] != '\0' ? run->skinId[i] : "default",
                (shot->quality >= 0 && shot->quality <= LV_DIR_QUALITY_ULTRA)
                    ? qualities[shot->quality] : "?");
      } else {
        fprintf(stderr, "shot %s: %.2f to %.2f s, %s view at %dx, skin %s\n", shot->name,
                shot->fromMs / 1000.0, shot->toMs / 1000.0, dirViewName(shot->view),
                shot->frameCount > 0 ? lvDirWindowZoom(shot, run->file->height)
                                     : lvDirShotZoom(run->file, shot),
                run->skinId[i][0] != '\0' ? run->skinId[i] : "default");
      }
      if (run->writeSequence) {
        fprintf(stderr, "  in the sequence from picture %d\n", run->seqStart[i]);
      }
    }
    if (!dirShoot(run, i, err, sizeof(err))) {
      fprintf(stderr, "WbvRender: %s: line %d: shot %s: %s\n", filePath, shot->line,
              shot->name, err);
      result = 1;
    }
  }

done:
  if (run->wantsRecording) dirHostDown(run);
  if (run->ttfUp) TTF_Quit();
  {
    bool closed = wbvOutClose(run->shotOut, err, sizeof(err));
    run->shotOut = NULL;
    if (!closed && result == 0) {
      fprintf(stderr, "WbvRender: %s\n", err);
      result = 1;
    }
    closed = wbvOutClose(run->seqOut, err, sizeof(err));
    run->seqOut = NULL;
    if (!closed && result == 0) {
      fprintf(stderr, "WbvRender: %s\n", err);
      result = 1;
    }
  }
  if (result == 0 && run->writeSequence && !run->quiet) {
    fprintf(stderr, "  the sequence: %d pictures, %.2f s, %s\n", run->seqTotal,
            (double)run->seqTotal / run->file->rate, run->seqPattern);
  }
  if (result == 0 && run->videoPath[0] != '\0' && !dirMakeVideo(run)) result = 1;
  if (result == 0 && run->joinPath[0] != '\0' && !dirJoinVideos(run)) result = 1;
  if (result == 0 && !run->quiet) {
    fprintf(stderr, "WbvRender: done in %.1f s\n",
            (double)(SDL_GetPerformanceCounter() - runStart) /
                (double)SDL_GetPerformanceFrequency());
  }
  free(run->file);
  free(run);
  return result;
}
