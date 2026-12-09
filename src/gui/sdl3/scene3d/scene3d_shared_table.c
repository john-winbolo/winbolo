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
 *Name:          Scene3D Shared Table
 *Filename:      scene3d_shared_table.c
 *Author:        John Morrison
 *Creation Date: 4/12/26
 *LAST MODIFIED: 4/12/26
 *Purpose:
 *  Who makes the 3D view's shared pipelines for a device, and who waits
 *  for them (scene3d_shared_table.h).
 *********************************************************/

#include "scene3d_shared_table.h"

SDL_Mutex *scene3dSharedTableLock(Scene3dSharedTable *t) {
  SDL_LockSpinlock(&t->making);
  if (t->lock == NULL) {
    t->lock = SDL_CreateMutex();
    t->changed = SDL_CreateCondition();
  }
  SDL_UnlockSpinlock(&t->making);
  return t->lock;
}

/* The entry for key and asked, or NULL. The caller holds the lock. */
static Scene3dSharedEntry *tableFind(const Scene3dSharedTable *t,
                                     const void *key, int asked) {
  for (Scene3dSharedEntry *e = t->list; e != NULL; e = e->next) {
    if (e->key == key && e->asked == asked) {
      return e;
    }
  }
  return NULL;
}

/* Takes e out of the list, where it is in it. The caller holds the lock. */
static void tableUnlink(Scene3dSharedTable *t, Scene3dSharedEntry *e) {
  for (Scene3dSharedEntry **at = &t->list; *at != NULL; at = &(*at)->next) {
    if (*at == e) {
      *at = e->next;
      return;
    }
  }
}

static bool tableKept(const Scene3dSharedTable *t, const void *key) {
  for (int i = 0; i < SCENE3D_SHARED_KEPT_MAX; i++) {
    if (t->kept[i] == key) {
      return true;
    }
  }
  return false;
}

/* A new entry, registered as building. The caller holds the lock. */
static Scene3dSharedEntry *tableRegister(Scene3dSharedTable *t,
                                         const void *key, int asked,
                                         int holders) {
  Scene3dSharedEntry *e = SDL_calloc(1, sizeof *e);
  if (e == NULL) {
    return NULL;
  }
  e->key = key;
  e->asked = asked;
  e->holders = holders;
  e->building = true;
  e->next = t->list;
  t->list = e;
  return e;
}

Scene3dSharedEntry *scene3dSharedTableHold(Scene3dSharedTable *t,
                                           const void *key, int asked,
                                           bool *build) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  *build = false;
  SDL_LockMutex(lock);
  for (;;) {
    Scene3dSharedEntry *e = tableFind(t, key, asked);
    if (e == NULL) {
      e = tableRegister(t, key, asked, 1);
      *build = e != NULL;
      SDL_UnlockMutex(lock);
      return e;
    }
    e->holders++;
    while (e->building) {
      SDL_WaitCondition(t->changed, lock);
    }
    if (e->built != NULL) {
      SDL_UnlockMutex(lock);
      return e;
    }
    /* Not made: Publish took it out of the list, and the last holder frees
       it. Given up rather than failed, it is asked for again, and this
       drawer makes it where nobody else has started to meanwhile. */
    bool failed = e->failed;
    if (--e->holders <= 0) {
      SDL_free(e);
    }
    if (failed) {
      SDL_UnlockMutex(lock);
      return NULL;
    }
  }
}

int scene3dSharedTableClaim(Scene3dSharedTable *t, const void *key, int asked,
                            Scene3dSharedEntry **entry) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  int answer;
  *entry = NULL;
  SDL_LockMutex(lock);
  Scene3dSharedEntry *e = tableFind(t, key, asked);
  if (e == NULL) {
    e = tableRegister(t, key, asked, 0);
    answer = e != NULL ? SCENE3D_SHARED_BUILD : SCENE3D_SHARED_NONE;
    *entry = e;
  } else if (e->building) {
    e->holders++;
    answer = SCENE3D_SHARED_WAIT;
    *entry = e;
  } else {
    /* Every entry in the list that is not building has its set. */
    answer = SCENE3D_SHARED_MADE;
  }
  SDL_UnlockMutex(lock);
  return answer;
}

int scene3dSharedTableWait(Scene3dSharedTable *t, Scene3dSharedEntry *e,
                           Sint32 ms) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  int answer;
  SDL_LockMutex(lock);
  if (e->building && ms > 0) {
    (void)SDL_WaitConditionTimeout(t->changed, lock, ms);
  }
  if (e->building) {
    answer = SCENE3D_SHARED_WAITING;
  } else if (e->built != NULL) {
    answer = SCENE3D_SHARED_THERE;
  } else {
    answer = e->failed ? SCENE3D_SHARED_FAILED : SCENE3D_SHARED_DROPPED;
  }
  SDL_UnlockMutex(lock);
  return answer;
}

void scene3dSharedTablePublish(Scene3dSharedTable *t, Scene3dSharedEntry *e,
                               void *built, bool failed) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  SDL_LockMutex(lock);
  e->built = built;
  e->building = false;
  if (built != NULL) {
    SDL_SetAtomicInt(&e->made, 1000);
  } else {
    e->failed = failed;
    tableUnlink(t, e);
  }
  SDL_BroadcastCondition(t->changed);
  if (built == NULL && e->holders <= 0) {
    SDL_free(e);
  }
  SDL_UnlockMutex(lock);
}

Scene3dSharedEntry *scene3dSharedTableLetGo(Scene3dSharedTable *t,
                                            Scene3dSharedEntry *e) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  Scene3dSharedEntry *idle = NULL;
  SDL_LockMutex(lock);
  e->holders--;
  if (e->holders <= 0 && !e->building) {
    if (e->built == NULL) {
      /* Not made, and already out of the list. */
      SDL_free(e);
    } else if (!tableKept(t, e->key)) {
      tableUnlink(t, e);
      idle = e;
    }
  }
  SDL_UnlockMutex(lock);
  return idle;
}

bool scene3dSharedTableMade(Scene3dSharedTable *t, const void *key,
                            int asked) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  SDL_LockMutex(lock);
  const Scene3dSharedEntry *e = tableFind(t, key, asked);
  bool made = e != NULL && !e->building && e->built != NULL;
  SDL_UnlockMutex(lock);
  return made;
}

bool scene3dSharedTableBuilding(Scene3dSharedTable *t, const void *key,
                                int asked) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  SDL_LockMutex(lock);
  const Scene3dSharedEntry *e = tableFind(t, key, asked);
  bool building = e != NULL && e->building;
  SDL_UnlockMutex(lock);
  return building;
}

void scene3dSharedTableMarkLost(Scene3dSharedTable *t, const void *key) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  SDL_LockMutex(lock);
  for (Scene3dSharedEntry *e = t->list; e != NULL; e = e->next) {
    if (e->key == key) {
      SDL_SetAtomicInt(&e->lost, 1);
    }
  }
  SDL_UnlockMutex(lock);
}

bool scene3dSharedEntryLost(Scene3dSharedEntry *e) {
  return e != NULL && SDL_GetAtomicInt(&e->lost) != 0;
}

int scene3dSharedTableKeep(Scene3dSharedTable *t, const void *key, bool keep,
                           Scene3dSharedEntry **idle, int max) {
  SDL_Mutex *lock = scene3dSharedTableLock(t);
  int count = 0;
  SDL_LockMutex(lock);
  for (int i = 0; i < SCENE3D_SHARED_KEPT_MAX; i++) {
    if (t->kept[i] == key) {
      t->kept[i] = NULL;
    }
  }
  if (keep) {
    for (int i = 0; i < SCENE3D_SHARED_KEPT_MAX; i++) {
      if (t->kept[i] == NULL) {
        t->kept[i] = key;
        break;
      }
    }
  } else {
    Scene3dSharedEntry *e = t->list;
    while (e != NULL && count < max) {
      Scene3dSharedEntry *next = e->next;
      if (e->key == key && e->holders <= 0 && !e->building) {
        tableUnlink(t, e);
        idle[count++] = e;
      }
      e = next;
    }
  }
  SDL_UnlockMutex(lock);
  return count;
}
