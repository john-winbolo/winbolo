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
 *Name:          Scene3D Skin Share
 *Filename:      scene3d_skin_share.h
 *Purpose:
 *  One Scene3dSkin (scene3d_skin.h) for every 3D view in
 *  the process that draws the same skin, so that a skin's
 *  files are read, its images decoded and its models built
 *  once, by whichever view asks first, and not once for
 *  each view.
 *
 *  A skin is named by a key its host gives: the active
 *  skin's serial, which changes whenever another skin is
 *  made active. Views given the same key share one skin,
 *  made with the provider the first of them gave. Every
 *  view given no provider shares the one skin of built-in
 *  models. A provider given with key 0 makes a skin that
 *  is not shared.
 *
 *  A share is held by each of its views and goes when the
 *  last lets go, but for the one let go of last of all,
 *  which is kept: a view made soon after on the same skin
 *  (a map preview after the menu's background game has
 *  gone) takes it as it was. A share of another key held
 *  for the first time, or scene3dSkinShareForgetKept, lets
 *  the kept one go.
 *
 *  The list of shares is locked, so a share may be held
 *  and let go of on any thread. What is in a share's skin
 *  is not: it is read and built on the thread that draws,
 *  as all the views that share it are.
 *********************************************************/

#ifndef SCENE3D_SKIN_SHARE_H
#define SCENE3D_SKIN_SHARE_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_skin.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Scene3dSkinShare Scene3dSkinShare;

/* One more holder of the share for key and provider, made where there is
 * none: a skin with the provider set (scene3dSkinSetProvider). The skin then
 * owns the provider's ctx. Where the share is already there, or none can be
 * made for want of memory (NULL), the ctx is handed back at once
 * (Scene3dSkinProvider.drop). provider NULL, or with a NULL fetch, is the
 * built-in models, whatever the key; a provider with key 0 has a share of
 * its own. */
Scene3dSkinShare *scene3dSkinShareHold(uint64_t key,
                                       const Scene3dSkinProvider *provider);

/* As scene3dSkinShareHold, but a share it makes is brief: a skin looked at
 * for a moment beside the one the game draws (a skin previewed in the
 * Settings window). Its making lets no kept share go, and it goes with its
 * last holder rather than being kept, so the skin the game was drawing is
 * there as it was afterwards. Found by its key as any other share, so a view
 * given that key holds it too, and stays brief whoever holds it. Where the
 * share is there already it is held as it is. */
Scene3dSkinShare *scene3dSkinShareHoldBrief(
    uint64_t key, const Scene3dSkinProvider *provider);

/* One holder fewer. The last let go of is kept with none (see above), but
 * for a brief one; NULL does nothing. */
void scene3dSkinShareLetGo(Scene3dSkinShare *share);

/* The share's skin, the same for as long as the share is held. */
Scene3dSkin *scene3dSkinShareSkin(const Scene3dSkinShare *share);

/* How many hold it now. */
int scene3dSkinShareHolders(const Scene3dSkinShare *share);

/* How many shares there are now, kept or held, but for those of a provider
 * given with key 0. */
int scene3dSkinShareCount(void);

/* Lets go of the share kept with no holders, if any: for a process
 * shutting down. */
void scene3dSkinShareForgetKept(void);

/* Whether the share of a skin's key is there, held or kept, with every one of
 * its files read ahead (scene3dSkinWarmed). False for key 0. */
bool scene3dSkinShareWarmed(uint64_t key);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_SKIN_SHARE_H */
