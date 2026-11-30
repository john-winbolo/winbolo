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
#include "scene3d/scene3d_view.h"
#include "../../common/wb_log.h"

#define DEBUG_ENV "WINBOLO_DEBUG_SKIN3D"

/* The skin's file `name`, copied into a malloc'd block for the view's skin,
 * read under skin_source's lock so the source cannot be closed under it. The
 * active skin's only while it is still the one the view was told of: a skin
 * changed since gives nothing until the next sync tells the view. */
static bool hostFetch(void *ctx, const char *name, uint8_t **data,
                      size_t *size) {
  Scene3dSkinHost *h = (Scene3dSkinHost *)ctx;
  SkinSource *src;
  void *buf = NULL;
  size_t len = 0;
  bool ok = false;

  skinSourceLock();
  src = h->debug != NULL ? h->debug : skinGetActiveSource();
  if (src != NULL &&
      (h->debug != NULL || skinSourceSerial(src) == h->serial)) {
    ok = skinSourceRead(src, name, &buf, &len);
  }
  skinSourceUnlock();
  if (!ok) {
    return false;
  }
  if (len > SCENE3D_GLTF_READ_FILE_MAX) {
    /* The reader would refuse it by its length; it is not copied to be. */
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                "3D view (%s): skin file %s refused: the file is over the "
                "size limit",
                h->who != NULL ? h->who : "?", name);
    SDL_free(buf);
    return false;
  }
  *data = (uint8_t *)malloc(len > 0 ? len : 1);
  if (*data == NULL) {
    SDL_free(buf);
    return false;
  }
  memcpy(*data, buf, len);
  *size = len;
  SDL_free(buf);
  return true;
}

static void hostNote(void *ctx, const char *name, const char *reason) {
  const Scene3dSkinHost *h = (const Scene3dSkinHost *)ctx;
  const char *who = h->who != NULL ? h->who : "?";
  if (reason == NULL) {
    WB_LOG_INFO(WB_LOG_CAT_GUI, "3D view (%s): skin model %s used", who, name);
  } else {
    WB_LOG_WARN(WB_LOG_CAT_GUI, "3D view (%s): skin model %s refused: %s",
                who, name, reason);
  }
}

static void hostUnused(void *ctx, const char *name, const char *reason) {
  const Scene3dSkinHost *h = (const Scene3dSkinHost *)ctx;
  WB_LOG_INFO(WB_LOG_CAT_GUI,
              "3D view (%s): skin model %s: its texture is not drawn: %s",
              h->who != NULL ? h->who : "?", name, reason);
}

/* Whether a file is one of the sky's images and not the ground's. */
static bool hostIsSky(const char *name) {
  return SDL_strncmp(name, SCENE3D_SKIN_FOLDER "sky_",
                     SDL_strlen(SCENE3D_SKIN_FOLDER "sky_")) == 0;
}

static void hostImage(void *ctx, const char *name, const char *reason) {
  const Scene3dSkinHost *h = (const Scene3dSkinHost *)ctx;
  const char *who = h->who != NULL ? h->who : "?";
  if (hostIsSky(name)) {
    if (reason == NULL) {
      WB_LOG_INFO(WB_LOG_CAT_GUI, "3D view (%s): skin sky image %s used",
                  who, name);
    } else {
      WB_LOG_WARN(WB_LOG_CAT_GUI,
                  "3D view (%s): skin sky image %s refused: %s; the "
                  "built-in mark is drawn",
                  who, name, reason);
    }
    return;
  }
  if (reason == NULL) {
    WB_LOG_INFO(WB_LOG_CAT_GUI, "3D view (%s): skin ground image %s used",
                who, name);
  } else {
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                "3D view (%s): skin ground image %s refused: %s; that "
                "surface keeps the built-in look",
                who, name, reason);
  }
}

static void hostRemark(void *ctx, const char *name, const char *what) {
  const Scene3dSkinHost *h = (const Scene3dSkinHost *)ctx;
  /* The ground's images are remarked on as well as the models. */
  bool ground = SDL_strncmp(name, SCENE3D_SKIN_FOLDER "ground_",
                            SDL_strlen(SCENE3D_SKIN_FOLDER "ground_")) == 0;
  WB_LOG_INFO(WB_LOG_CAT_GUI, "3D view (%s): skin %s %s: %s",
              h->who != NULL ? h->who : "?",
              ground ? "ground image" : hostIsSky(name) ? "sky image" : "model",
              name, what);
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
  scene3dLookFromSkin(&look, have ? &info.scene3d : NULL);
  scene3dLookSetPalette(&look, have ? &info.scene3dPalette : NULL);
  scene3dLookSetBuildings(&look, have ? &info.scene3dBuildings : NULL);
  scene3dLookSetCover(&look, have ? &info.scene3dCover : NULL);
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

void scene3dSkinHostSync(Scene3dSkinHost *h, struct Scene3dView *view,
                         const char *who) {
  Scene3dSkinProvider provider;
  uint64_t serial;

  if (h == NULL || view == NULL) {
    return;
  }
  h->who = who;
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
  memset(&provider, 0, sizeof provider);
  provider.fetch = hostFetch;
  provider.note = hostNote;
  provider.unused = hostUnused;
  provider.remark = hostRemark;
  provider.image = hostImage;
  provider.ctx = h;
  scene3dViewSetSkinModels(view, h->debug != NULL || serial != 0 ? &provider
                                                                 : NULL);
  hostSetLook(h, view);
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
  h->debugTried = false;
  h->debugAsked = false;
  h->told = false;
  h->view = NULL;
  h->serial = 0;
}
