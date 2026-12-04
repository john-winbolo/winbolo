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
 *Filename:      scene3d_skin_share.c
 *Purpose:
 *  See scene3d_skin_share.h.
 *********************************************************/

#include "scene3d_skin_share.h"

#include <stdlib.h>

#include <SDL3/SDL.h>

struct Scene3dSkinShare {
  uint64_t                 key;
  bool                     builtIn; /* the built-in models' share */
  bool                     listed;  /* in the list, found by key */
  bool                     brief;   /* goes with its last holder, never kept
                                       (scene3dSkinShareHoldBrief) */
  int                      holders;
  Scene3dSkin             *skin;
  struct Scene3dSkinShare *next;
};

static Scene3dSkinShare *gShares = NULL;
/* The share let go of last, kept with no holders; NULL for none. */
static Scene3dSkinShare *gKept = NULL;

/* The lock over the list, made the first time it is wanted. */
static SDL_Mutex *shareLock(void) {
  static SDL_Mutex   *lock = NULL;
  static SDL_SpinLock making = 0;
  SDL_LockSpinlock(&making);
  if (lock == NULL) {
    lock = SDL_CreateMutex();
  }
  SDL_UnlockSpinlock(&making);
  return lock;
}

/* Takes share out of the list. The caller holds the lock. */
static void shareUnlink(Scene3dSkinShare *share) {
  Scene3dSkinShare **at;
  for (at = &gShares; *at != NULL; at = &(*at)->next) {
    if (*at == share) {
      *at = share->next;
      break;
    }
  }
  if (gKept == share) {
    gKept = NULL;
  }
  share->listed = false;
}

static void shareFree(Scene3dSkinShare *share) {
  if (share == NULL) {
    return;
  }
  scene3dSkinDestroy(share->skin);
  free(share);
}

/* The kept share, taken out of the list for the caller to free once the
 * lock is let go of. The caller holds the lock. */
static Scene3dSkinShare *shareTakeKept(void) {
  Scene3dSkinShare *kept = gKept;
  if (kept != NULL) {
    shareUnlink(kept);
  }
  return kept;
}

static void dropCtx(const Scene3dSkinProvider *provider) {
  if (provider != NULL && provider->drop != NULL) {
    provider->drop(provider->ctx);
  }
}

/* scene3dSkinShareHold and scene3dSkinShareHoldBrief: brief makes a new
 * share one that lets no kept share go and is not kept itself. */
static Scene3dSkinShare *shareHold(uint64_t key,
                                   const Scene3dSkinProvider *provider,
                                   bool brief) {
  bool builtIn = provider == NULL || provider->fetch == NULL;
  bool listed = builtIn || key != 0;
  Scene3dSkinShare *share = NULL;
  Scene3dSkinShare *gone = NULL;
  SDL_Mutex *lock;

  if (builtIn) {
    /* Nothing to read from: the ctx, if any, is not wanted. */
    dropCtx(provider);
    provider = NULL;
    key = 0;
  }
  lock = shareLock();
  SDL_LockMutex(lock);
  if (listed) {
    for (share = gShares; share != NULL; share = share->next) {
      if (share->builtIn == builtIn && share->key == key) {
        break;
      }
    }
  }
  if (share != NULL) {
    if (gKept == share) {
      gKept = NULL;
    }
    share->holders++;
    SDL_UnlockMutex(lock);
    dropCtx(provider);
    return share;
  }
  /* A new skin: one kept for another is let go of. The built-in models'
   * share is made beside a skin's, for a view not yet told of the skin, and
   * leaves it, as a brief one does: it is looked at for a moment beside the
   * skin the game draws. */
  if (!builtIn && !brief && gKept != NULL && !gKept->builtIn) {
    gone = shareTakeKept();
  }
  share = (Scene3dSkinShare *)calloc(1, sizeof(*share));
  if (share != NULL) {
    share->skin = scene3dSkinCreate();
    if (share->skin == NULL) {
      free(share);
      share = NULL;
    }
  }
  if (share == NULL) {
    SDL_UnlockMutex(lock);
    shareFree(gone);
    dropCtx(provider);
    return NULL;
  }
  scene3dSkinSetProvider(share->skin, provider);
  share->key = key;
  share->builtIn = builtIn;
  share->brief = brief && !builtIn;
  share->holders = 1;
  if (listed) {
    share->listed = true;
    share->next = gShares;
    gShares = share;
  }
  SDL_UnlockMutex(lock);
  shareFree(gone);
  return share;
}

Scene3dSkinShare *scene3dSkinShareHold(uint64_t key,
                                       const Scene3dSkinProvider *provider) {
  return shareHold(key, provider, false);
}

Scene3dSkinShare *scene3dSkinShareHoldBrief(
    uint64_t key, const Scene3dSkinProvider *provider) {
  return shareHold(key, provider, true);
}

void scene3dSkinShareLetGo(Scene3dSkinShare *share) {
  Scene3dSkinShare *gone = NULL;
  SDL_Mutex *lock;
  if (share == NULL) {
    return;
  }
  lock = shareLock();
  SDL_LockMutex(lock);
  if (--share->holders <= 0) {
    if (!share->listed) {
      gone = share;
    } else if (share->builtIn || share->brief) {
      /* The built-in models hold no files: nothing is kept for them. Nor is
         a brief share, which would take the kept one's place. */
      shareUnlink(share);
      gone = share;
    } else {
      /* Kept in place of the one kept before, which goes. */
      if (gKept != share) {
        gone = shareTakeKept();
      }
      gKept = share;
    }
  }
  SDL_UnlockMutex(lock);
  shareFree(gone);
}

Scene3dSkin *scene3dSkinShareSkin(const Scene3dSkinShare *share) {
  return share != NULL ? share->skin : NULL;
}

int scene3dSkinShareHolders(const Scene3dSkinShare *share) {
  int holders;
  SDL_Mutex *lock;
  if (share == NULL) {
    return 0;
  }
  lock = shareLock();
  SDL_LockMutex(lock);
  holders = share->holders;
  SDL_UnlockMutex(lock);
  return holders;
}

int scene3dSkinShareCount(void) {
  int count = 0;
  const Scene3dSkinShare *share;
  SDL_Mutex *lock = shareLock();
  SDL_LockMutex(lock);
  for (share = gShares; share != NULL; share = share->next) {
    count++;
  }
  SDL_UnlockMutex(lock);
  return count;
}

void scene3dSkinShareForgetKept(void) {
  Scene3dSkinShare *gone;
  SDL_Mutex *lock = shareLock();
  SDL_LockMutex(lock);
  gone = shareTakeKept();
  SDL_UnlockMutex(lock);
  shareFree(gone);
}

bool scene3dSkinShareWarmed(uint64_t key) {
  bool warmed = false;
  const Scene3dSkinShare *share;
  SDL_Mutex *lock;
  if (key == 0) {
    return false;
  }
  lock = shareLock();
  SDL_LockMutex(lock);
  for (share = gShares; share != NULL; share = share->next) {
    if (!share->builtIn && share->key == key) {
      warmed = scene3dSkinWarmed(share->skin);
      break;
    }
  }
  SDL_UnlockMutex(lock);
  return warmed;
}
