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
 *Name:          Scene3D Skin Host
 *Filename:      scene3d_skin_host.c
 *Purpose:
 *  See scene3d_skin_host.h.
 *********************************************************/

#include "scene3d_skin_host.h"

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "skin_source.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_skin.h"
#include "scene3d/scene3d_skin_share.h"
#include "scene3d/scene3d_view.h"
#include "../../common/wb_log.h"

#define DEBUG_ENV "WINBOLO_DEBUG_SKIN3D"

/* What the skin every view of the same skin shares (scene3d_skin_share.h)
 * reads its files through: the active skin's while it is still the one of
 * `serial`, or WINBOLO_DEBUG_SKIN3D's, opened for it. Made by the sync that
 * tells a view of a skin and owned from then on by that skin, which drops it
 * when it goes (hostFilesDrop), or dropped at once where the views already
 * share a skin for it. */
typedef struct HostFiles {
  uint64_t    serial;
  SkinSource *debug;  /* a skin of its own to read: WINBOLO_DEBUG_SKIN3D's,
                         or a skin a preview shows (scene3dSkinHostProvider) */
} HostFiles;

/* The share of WINBOLO_DEBUG_SKIN3D's skin, which stands in for every skin;
 * a serial is never this. */
#define DEBUG_SHARE UINT64_MAX

/* The log names the views together, since the files are read for all of
 * them by whichever wants a model first. */
#define FILES_WHO "3D views"

static void hostFilesDrop(void *ctx) {
  HostFiles *files = (HostFiles *)ctx;
  if (files == NULL) {
    return;
  }
  skinSourceClose(files->debug);
  free(files);
}

/* The skin's file `name`, read into a malloc'd block for the shared skin,
 * under skin_source's lock so the source cannot be closed under it (and, for
 * an archive, because its one read cursor is only safe under that lock). The
 * active skin's only while it is still the one the views were told of: a
 * skin changed since gives nothing, and the next sync of each view tells it
 * of the new one.
 *
 * The reader refuses a file over SCENE3D_GLTF_READ_FILE_MAX, so no more than
 * one byte past that is read: a larger file is found to be too large without
 * reading, or inflating, the rest of it while the lock is held. */
static bool hostFetch(void *ctx, const char *name, uint8_t **data,
                      size_t *size) {
  const HostFiles *files = (const HostFiles *)ctx;
  SkinSource *src;
  uint8_t *buf;
  uint8_t *fit;
  size_t len = 0;
  bool ok = false;

  if (files == NULL) {
    return false;
  }
  buf = (uint8_t *)malloc((size_t)SCENE3D_GLTF_READ_FILE_MAX + 1);
  if (buf == NULL) {
    return false;
  }
  skinSourceLock();
  src = files->debug != NULL ? files->debug : skinGetActiveSource();
  if (src != NULL &&
      (files->debug != NULL || skinSourceSerial(src) == files->serial)) {
    ok = skinSourceReadHead(src, name, buf,
                            (size_t)SCENE3D_GLTF_READ_FILE_MAX + 1, &len);
  }
  skinSourceUnlock();
  if (!ok) {
    free(buf);
    return false;
  }
  if (len > SCENE3D_GLTF_READ_FILE_MAX) {
    /* The reader would refuse it by its length; it is not read further. */
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                FILES_WHO ": skin file %s refused: the file is over the "
                "size limit",
                name);
    free(buf);
    return false;
  }
  /* Down to the file's own size. */
  fit = (uint8_t *)realloc(buf, len > 0 ? len : 1);
  *data = fit != NULL ? fit : buf;
  *size = len;
  return true;
}

static void hostNote(void *ctx, const char *name, const char *reason) {
  (void)ctx;
  if (reason == NULL) {
    WB_LOG_INFO(WB_LOG_CAT_GUI, FILES_WHO ": skin model %s used", name);
  } else {
    WB_LOG_WARN(WB_LOG_CAT_GUI, FILES_WHO ": skin model %s refused: %s",
                name, reason);
  }
}

static void hostUnused(void *ctx, const char *name, const char *reason) {
  (void)ctx;
  WB_LOG_INFO(WB_LOG_CAT_GUI,
              FILES_WHO ": skin model %s: its texture is not drawn: %s", name,
              reason);
}

/* Whether a file is one of the sky's images and not the ground's. */
static bool hostIsSky(const char *name) {
  return SDL_strncmp(name, SCENE3D_SKIN_FOLDER "sky_",
                     SDL_strlen(SCENE3D_SKIN_FOLDER "sky_")) == 0;
}

static void hostImage(void *ctx, const char *name, const char *reason) {
  (void)ctx;
  if (hostIsSky(name)) {
    if (reason == NULL) {
      WB_LOG_INFO(WB_LOG_CAT_GUI, FILES_WHO ": skin sky image %s used", name);
    } else {
      WB_LOG_WARN(WB_LOG_CAT_GUI,
                  FILES_WHO ": skin sky image %s refused: %s; the built-in "
                  "mark is drawn",
                  name, reason);
    }
    return;
  }
  if (reason == NULL) {
    WB_LOG_INFO(WB_LOG_CAT_GUI, FILES_WHO ": skin ground image %s used", name);
  } else {
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                FILES_WHO ": skin ground image %s refused: %s; that surface "
                "keeps the built-in look",
                name, reason);
  }
}

static void hostRemark(void *ctx, const char *name, const char *what) {
  (void)ctx;
  /* The ground's images are remarked on as well as the models. */
  bool ground = SDL_strncmp(name, SCENE3D_SKIN_FOLDER "ground_",
                            SDL_strlen(SCENE3D_SKIN_FOLDER "ground_")) == 0;
  WB_LOG_INFO(WB_LOG_CAT_GUI, FILES_WHO ": skin %s %s: %s",
              ground ? "ground image" : hostIsSky(name) ? "sky image" : "model",
              name, what);
}

/* The provider's parts every host's skin is read through. */
static void hostProviderParts(Scene3dSkinProvider *provider) {
  memset(provider, 0, sizeof *provider);
  provider->fetch = hostFetch;
  provider->note = hostNote;
  provider->unused = hostUnused;
  provider->remark = hostRemark;
  provider->image = hostImage;
  provider->drop = hostFilesDrop;
}

/* Opens WINBOLO_DEBUG_SKIN3D's skin the first time it is asked for. */
static void openDebug(Scene3dSkinHost *h) {
  const char *path;
  if (h->debugTried) {
    return;
  }
  h->debugTried = true;
  path = SDL_getenv(DEBUG_ENV);
  if (path == NULL || path[0] == '\0') {
    return;
  }
  h->debugAsked = true;
  h->debug = skinSourceOpen(path);
  if (h->debug != NULL) {
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "3D view (%s): models and colours from %s (" DEBUG_ENV
                ") in place of the active skin's",
                h->who != NULL ? h->who : "?", path);
  } else {
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                "3D view (%s): " DEBUG_ENV " names %s, which does not open "
                "as a skin; the built-in models and colours are drawn",
                h->who != NULL ? h->who : "?", path);
  }
}

/* The look of a skin read from its skin.ini, NULL info for none. */
static void hostLookFromInfo(const SkinInfo *info, Scene3dLook *look) {
  scene3dLookFromSkin(look, info != NULL ? &info->scene3d : NULL);
  scene3dLookSetPalette(look, info != NULL ? &info->scene3dPalette : NULL);
  scene3dLookSetBuildings(look, info != NULL ? &info->scene3dBuildings : NULL);
  scene3dLookSetCover(look, info != NULL ? &info->scene3dCover : NULL);
}

void scene3dSkinHostLookOf(SkinSource *src, Scene3dLook *look) {
  SkinInfo info;
  if (look == NULL) {
    return;
  }
  if (src != NULL) {
    skinSourceReadIni(src, &info);
  }
  hostLookFromInfo(src != NULL ? &info : NULL, look);
}

/* Hands the view the look of the skin's [Scene3d] section, its colours and
 * the points on its models: the WINBOLO_DEBUG_SKIN3D skin's when one is
 * named, or the active skin's, and the built-in look for none. */
static void hostSetLook(Scene3dSkinHost *h, struct Scene3dView *view) {
  const char *who = h->who != NULL ? h->who : "?";
  SkinSource *src;
  SkinInfo info;
  Scene3dLook look;
  bool have = false;
  int count;

  skinSourceLock();
  src = h->debug != NULL ? h->debug
                         : (h->debugAsked ? NULL : skinGetActiveSource());
  if (src != NULL) {
    skinSourceReadIni(src, &info);
    have = true;
  }
  skinSourceUnlock();
  hostLookFromInfo(have ? &info : NULL, &look);
  scene3dViewSetLook(view, &look);
  count = have ? skinScene3dCount(&info.scene3d) : 0;
  if (count > 0) {
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "3D view (%s): %d key%s from the skin's [Scene3d]",
                who, count, count == 1 ? "" : "s");
  } else if (have) {
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "3D view (%s): the skin has no [Scene3d] keys; the "
                "built-in look is drawn",
                who);
  }
}

/* How long telling a view of its skin took: its models, its trees among
 * them, and its look, read on this thread. */
static void hostTookLog(const Scene3dSkinHost *h, Uint64 began) {
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "3D view (%s): the skin's models and look taken in %.1f ms",
               h->who != NULL ? h->who : "?",
               (double)(SDL_GetTicksNS() - began) / 1.0e6);
}

/* A sync for a host that chose its skin (scene3dSkinHostChoose): the view
 * reads the chosen skin through a copy of it opened for the view's skin,
 * shared by the chosen source's serial, which no other source has; the
 * built-in models and look where the host chose none. */
static void hostSyncChosen(Scene3dSkinHost *h, struct Scene3dView *view) {
  const char *who = h->who != NULL ? h->who : "?";
  uint64_t serial = skinSourceSerial(h->own);
  Scene3dSkinProvider provider;
  Scene3dLook look;
  Uint64 began;

  if (h->told && h->view == view && h->serial == serial) {
    return;
  }
  h->told = true;
  h->view = view;
  h->serial = serial;
  began = SDL_GetTicksNS();
  if (h->own != NULL && scene3dSkinHostProvider(h->ownPath, &provider)) {
    scene3dViewSetSkinModels(view, &provider, serial);
    WB_LOG_INFO(WB_LOG_CAT_GUI, "3D view (%s): models and colours from %s",
                who, h->ownPath);
  } else {
    if (h->own != NULL) {
      WB_LOG_WARN(WB_LOG_CAT_GUI,
                  "3D view (%s): %s could not be opened again; the built-in "
                  "models are drawn",
                  who, h->ownPath);
    }
    scene3dViewSetSkinModels(view, NULL, 0);
  }
  scene3dSkinHostLookOf(h->own, &look);
  scene3dViewSetLook(view, &look);
  hostTookLog(h, began);
}

static void hostDropChosen(Scene3dSkinHost *h) {
  skinSourceClose(h->own);
  h->own = NULL;
  SDL_free(h->ownPath);
  h->ownPath = NULL;
  h->chosen = false;
}

bool scene3dSkinHostChoose(Scene3dSkinHost *h, const char *path) {
  SkinSource *src = NULL;
  char *copy = NULL;

  if (h == NULL) {
    return false;
  }
  if (path != NULL && path[0] != '\0') {
    src = skinSourceOpen(path);
    copy = SDL_strdup(path);
    if (src == NULL || copy == NULL) {
      skinSourceClose(src);
      SDL_free(copy);
      return false;
    }
  }
  hostDropChosen(h);
  h->chosen = path != NULL;
  h->own = src;
  h->ownPath = copy;
  h->told = false;
  return true;
}

void scene3dSkinHostSync(Scene3dSkinHost *h, struct Scene3dView *view,
                         const char *who) {
  Scene3dSkinProvider provider;
  HostFiles *files;
  uint64_t serial;
  Uint64 began;

  if (h == NULL || view == NULL) {
    return;
  }
  h->who = who;
  if (h->chosen) {
    hostSyncChosen(h, view);
    return;
  }
  openDebug(h);
  if (h->debugAsked) {
    /* The folder stands in for every skin, so a skin change is nothing to
     * it; one that did not open leaves the built-in models. */
    serial = 0;
  } else {
    skinSourceLock();
    serial = skinSourceSerial(skinGetActiveSource());
    skinSourceUnlock();
  }
  if (h->told && h->view == view && h->serial == serial) {
    return;
  }
  h->told = true;
  h->view = view;
  h->serial = serial;
  began = SDL_GetTicksNS();
  files = NULL;
  if (h->debug != NULL || serial != 0) {
    files = (HostFiles *)calloc(1, sizeof(*files));
  }
  if (files != NULL) {
    files->serial = serial;
    if (h->debug != NULL) {
      /* Its own copy of the folder, for as long as the shared skin is. */
      files->debug = skinSourceOpen(SDL_getenv(DEBUG_ENV));
      if (files->debug == NULL) {
        free(files);
        files = NULL;
      }
    }
  }
  if (files == NULL) {
    /* No skin, or no memory for one: the built-in models. */
    scene3dViewSetSkinModels(view, NULL, 0);
    hostSetLook(h, view);
    hostTookLog(h, began);
    return;
  }
  hostProviderParts(&provider);
  provider.ctx = files;
  /* A skin with anything in 3d/ draws only the gulls and ducks its files
   * give; one of 2D art alone keeps the built-in ones. */
  skinSourceLock();
  provider.holds3d = skinSourceHasFolder(
      files->debug != NULL ? files->debug : skinGetActiveSource(), "3d");
  skinSourceUnlock();
  scene3dViewSetSkinModels(view, &provider,
                           h->debug != NULL ? DEBUG_SHARE : serial);
  hostSetLook(h, view);
  hostTookLog(h, began);
}

bool scene3dSkinHostModelsHeld(void) {
  const char *path = SDL_getenv(DEBUG_ENV);
  uint64_t serial;
  if (path != NULL && path[0] != '\0') {
    return scene3dSkinShareWarmed(DEBUG_SHARE);
  }
  skinSourceLock();
  serial = skinSourceSerial(skinGetActiveSource());
  skinSourceUnlock();
  return serial == 0 || scene3dSkinShareWarmed(serial);
}

bool scene3dSkinHostStandIn(void) {
  const char *path = SDL_getenv(DEBUG_ENV);
  return path != NULL && path[0] != '\0';
}

bool scene3dSkinHostProvider(const char *path,
                             Scene3dSkinProvider *provider) {
  HostFiles *files;
  if (path == NULL || path[0] == '\0' || provider == NULL) {
    return false;
  }
  files = (HostFiles *)calloc(1, sizeof(*files));
  if (files == NULL) {
    return false;
  }
  files->debug = skinSourceOpen(path);
  if (files->debug == NULL) {
    free(files);
    return false;
  }
  hostProviderParts(provider);
  provider->ctx = files;
  provider->holds3d = skinSourceHasFolder(files->debug, "3d");
  return true;
}

void scene3dSkinHostForget(Scene3dSkinHost *h) {
  if (h != NULL) {
    h->told = false;
    h->view = NULL;
  }
}

void scene3dSkinHostRelease(Scene3dSkinHost *h) {
  if (h == NULL) {
    return;
  }
  skinSourceClose(h->debug);
  h->debug = NULL;
  hostDropChosen(h);
  h->debugTried = false;
  h->debugAsked = false;
  h->told = false;
  h->view = NULL;
  h->serial = 0;
}
