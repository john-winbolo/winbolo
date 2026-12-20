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

/* The table of what the 3D view's drawers on one device share (its shaders'
 * pipelines, samplers and white textures), and who is making them. It knows
 * nothing of the GPU: an entry's set is a pointer its builder hands over, so
 * the unit tests can drive it with threads and plain pointers.
 *
 * One entry per key (a device) and sample count. Whoever finds no entry
 * registers one as building and makes the set; everyone else who asks for
 * it meanwhile waits for that one making, so a set is never made twice at
 * once. Two kinds of asker:
 *
 *   - A drawer being made (scene3dSharedTableHold): holds the entry for as
 *     long as it lives, and waits on its own thread for a making under way.
 *   - The game's preparation (scene3dSharedTableClaim): a thread of its own
 *     that must stay stoppable, so it never blocks for long; it waits in
 *     short timed waits (scene3dSharedTableWait) and may hold no drawer.
 *
 * A making ends one of three ways (scene3dSharedTablePublish): made; failed,
 * when every waiter gives up too; or given up (the preparation stopped),
 * when a drawer waiting for it makes the set itself instead. */

#ifndef SCENE3D_SHARED_TABLE_H
#define SCENE3D_SHARED_TABLE_H

#include <stdbool.h>

#include <SDL3/SDL.h>

typedef struct Scene3dSharedEntry {
  const void                *key;      /* the device */
  int                        asked;    /* the sample count */
  int                        holders;  /* drawers, and a waiting claim */
  bool                       building; /* a making is under way */
  bool                       failed;   /* its making could not make it */
  void                      *built;    /* the set; NULL while building, or
                                          where it was not made */
  SDL_AtomicInt              made;     /* how far its making has got, in
                                          thousandths, for those waiting */
  SDL_AtomicInt              lost;     /* 1 once a drawer on the device has
                                          found the device lost
                                          (scene3dSharedTableMarkLost) */
  struct Scene3dSharedEntry *next;
} Scene3dSharedEntry;

/* The most keys kept at once (scene3dSharedTableKeep). */
#define SCENE3D_SHARED_KEPT_MAX 8

/* All zero is an empty table; the lock and condition are made the first
 * time they are wanted. */
typedef struct Scene3dSharedTable {
  SDL_SpinLock        making;
  SDL_Mutex          *lock;
  SDL_Condition      *changed; /* a making ended */
  Scene3dSharedEntry *list;
  const void         *kept[SCENE3D_SHARED_KEPT_MAX];
} Scene3dSharedTable;

/* scene3dSharedTableClaim's answers. */
#define SCENE3D_SHARED_MADE  0 /* the set is there; *entry is NULL */
#define SCENE3D_SHARED_BUILD 1 /* registered as building: make it, then
                                  Publish */
#define SCENE3D_SHARED_WAIT  2 /* another is making it: Wait, then LetGo */
#define SCENE3D_SHARED_NONE  3 /* no memory */

/* scene3dSharedTableWait's answers. */
#define SCENE3D_SHARED_WAITING 0 /* still being made */
#define SCENE3D_SHARED_THERE   1 /* made */
#define SCENE3D_SHARED_FAILED  2 /* could not be made */
#define SCENE3D_SHARED_DROPPED 3 /* its maker gave up; ask again */

/* The lock, made the first time; the functions below take it themselves. */
SDL_Mutex *scene3dSharedTableLock(Scene3dSharedTable *t);

/* For a drawer: the entry for key and asked with one more holder, waiting
 * for a making under way. *build is set where the caller registered it and
 * must make the set and Publish it. NULL where the set could not be made
 * by the one making it, or with no memory. */
Scene3dSharedEntry *scene3dSharedTableHold(Scene3dSharedTable *t,
                                           const void *key, int asked,
                                           bool *build);

/* For the preparation, without waiting: see SCENE3D_SHARED_*. BUILD
 * registers an entry with no holder; WAIT adds one, let go of with
 * scene3dSharedTableLetGo. */
int scene3dSharedTableClaim(Scene3dSharedTable *t, const void *key, int asked,
                            Scene3dSharedEntry **entry);

/* Waits up to ms for the making of an entry the caller holds or is making
 * to end: SCENE3D_SHARED_WAITING where it has not. */
int scene3dSharedTableWait(Scene3dSharedTable *t, Scene3dSharedEntry *e,
                           Sint32 ms);

/* The end of a making: built is the set, or NULL where it was not made, when
 * failed says whether it could not be (true) or was given up (false). Wakes
 * everyone waiting. An entry with no set is taken out of the table, and the
 * table frees it once nothing holds it. A drawer that made it lets go of its
 * hold after (scene3dSharedTableLetGo) where it has no set. */
void scene3dSharedTablePublish(Scene3dSharedTable *t, Scene3dSharedEntry *e,
                               void *built, bool failed);

/* One holder fewer. An entry with a set, now held by nothing and with its
 * key not kept, is taken out and handed back for its set to be let go of
 * and the entry freed; NULL otherwise. One with no set is freed here. */
Scene3dSharedEntry *scene3dSharedTableLetGo(Scene3dSharedTable *t,
                                            Scene3dSharedEntry *e);

/* Whether the set for key and asked is made, and whether it is being. */
bool scene3dSharedTableMade(Scene3dSharedTable *t, const void *key, int asked);
bool scene3dSharedTableBuilding(Scene3dSharedTable *t, const void *key,
                                int asked);

/* Marks every entry of key as on a lost device, so that every drawer
 * holding one, and every drawer made on one later, finds it lost at once
 * (scene3dSharedEntryLost). */
void scene3dSharedTableMarkLost(Scene3dSharedTable *t, const void *key);

/* Whether e has been marked as on a lost device; false for NULL. Needs no
 * lock. */
bool scene3dSharedEntryLost(Scene3dSharedEntry *e);

/* Keeps key's entries while nothing holds them, or stops keeping them;
 * stopped, those held by nothing are taken out and put in idle (at most
 * max), to be freed. The count put there. */
int scene3dSharedTableKeep(Scene3dSharedTable *t, const void *key, bool keep,
                           Scene3dSharedEntry **idle, int max);

#endif /* SCENE3D_SHARED_TABLE_H */
