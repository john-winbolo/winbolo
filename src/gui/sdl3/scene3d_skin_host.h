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
 *Filename:      scene3d_skin_host.h
 *Purpose:
 *  Hands a 3D view the active skin's model files
 *  (3d/<name>.glb, see scene3d/scene3d_skin.h), its images
 *  for painted ground (3d/ground_<name>.png, which the view
 *  reads through the same provider) and the colours of its
 *  world (skin.ini's [Scene3d] section, see
 *  scene3d/scene3d_look.h), and tells it again when the
 *  active skin changes, for every host that draws through a
 *  view: the game, the menu's background game, the Log
 *  Viewer and the map editor.
 *
 *  A skin change is noticed by the active source's serial
 *  (skinSourceSerial), as map_colours.c notices one, so a
 *  host calls scene3dSkinHostSync once a frame and is told
 *  nothing. The serial is also the share every host's view
 *  is given (scene3dViewSetSkinModels), so all the views of
 *  the active skin read its files through one skin.
 *
 *  WINBOLO_DEBUG_SKIN3D set to a skin folder or archive
 *  takes the models and the colours from there in place of
 *  the active skin's, in every host, for trying them out
 *  without installing a skin.
 *
 *  A host may choose a skin for its view in place of the
 *  active one (scene3dSkinHostChoose): WbvRender's director
 *  scripts draw a shot's map in one skin and its 3D view
 *  in another. A host that chooses none is told of the
 *  active skin as above.
 *********************************************************/

#ifndef SCENE3D_SKIN_HOST_H
#define SCENE3D_SKIN_HOST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Scene3dView;
struct SkinSource;
struct Scene3dLook;
struct Scene3dSkinProvider;

/* One host's state: zero it to begin with. */
typedef struct Scene3dSkinHost {
  const char         *who;      /* the host, for the log */
  struct Scene3dView *view;     /* the view last told */
  bool                told;     /* view has been told of the skin below */
  uint64_t            serial;   /* that skin's serial, 0 for none */
  struct SkinSource  *debug;    /* WINBOLO_DEBUG_SKIN3D's skin, once opened */
  bool                debugTried;
  bool                debugAsked; /* WINBOLO_DEBUG_SKIN3D names a skin */
  /* The skin the host chose for its view (scene3dSkinHostChoose): when
   * chosen, own's, or the built-in look where own is NULL, in place of the
   * active skin's and of WINBOLO_DEBUG_SKIN3D's. */
  bool                chosen;
  struct SkinSource  *own;
  char               *ownPath;  /* own's folder or archive, SDL_malloc'd */
} Scene3dSkinHost;

/* Tells view where its models come from, and the colours of its world, if
 * it has not been told, or if the active skin has changed since. Cheap when
 * nothing has changed. who names the host in the log ("game", "menu", ...)
 * and must last as long as h. */
void scene3dSkinHostSync(Scene3dSkinHost *h, struct Scene3dView *view,
                         const char *who);

/* Chooses the skin the host's view is drawn in from the next sync on: NULL
 * for the active skin (as a host that never chooses), "" for the built-in
 * look, or a skin's folder or archive. False where path does not open as a
 * skin, the choice then left as it was. */
bool scene3dSkinHostChoose(Scene3dSkinHost *h, const char *path);

/* Makes the next sync tell the view again: for a host whose view is new. */
void scene3dSkinHostForget(Scene3dSkinHost *h);

/* Closes what the host opened, for a host whose view is gone, and forgets
 * its chosen skin. The view, if it is still there, must be told again or
 * destroyed. */
void scene3dSkinHostRelease(Scene3dSkinHost *h);

/* Whether the models of the skin a sync would tell a view of now are read
 * already: true where that is the built-in models, which are not read from
 * files, or where views share that skin with all its files read ahead
 * (scene3dSkinShareWarmed). */
bool scene3dSkinHostModelsHeld(void);
/* For a host that shows a skin other than the active one, as the Settings
 * window's preview of a skin does. */

/* The look a view is given for the skin src, as a sync gives the active
 * skin's: its [Scene3d], [Scene3dPalette], [Scene3dBuildings] and
 * [Scene3dCover] sections, and the built-in look for NULL. Any thread. */
void scene3dSkinHostLookOf(struct SkinSource *src, struct Scene3dLook *look);

/* A provider that reads the skin at path as a sync's reads the active
 * skin's (scene3d_skin.h), through a copy of the skin opened for it alone,
 * which the skin made with it closes when it is done with it
 * (Scene3dSkinProvider.drop). False, with nothing opened, where path does
 * not open as a skin. Any thread. */
bool scene3dSkinHostProvider(const char *path,
                             struct Scene3dSkinProvider *provider);

/* Whether WINBOLO_DEBUG_SKIN3D names a skin, which stands in for every skin
 * in every host. */
bool scene3dSkinHostStandIn(void);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_SKIN_HOST_H */
