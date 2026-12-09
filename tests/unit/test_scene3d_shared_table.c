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
 * The table of the 3D view's shared pipelines
 * (scene3d_shared_table.c), driven by threads and plain
 * pointers in place of the GPU: two drawers asking at once
 * make the set once; a drawer made while the game's
 * preparation is making it waits for that making; a making
 * given up is made by the drawer waiting for it; a failed
 * one wakes its waiters with nothing; a kept key keeps its
 * entry; a device found lost is lost for all its entries.
 *********************************************************/

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "scene3d/scene3d_shared_table.h"

/* A key and a set: only their addresses matter. */
static int s_device;
static int s_setA, s_setB;

static void tableFree(Scene3dSharedTable *t) {
    SDL_DestroyCondition(t->changed);
    SDL_DestroyMutex(t->lock);
}

/* A drawer being made on a thread of its own: holds the entry, making the
 * set where it registered it. */
typedef struct {
    Scene3dSharedTable *table;
    SDL_AtomicInt      *builds; /* makings done by these threads */
    SDL_AtomicInt       go;     /* set to start */
    SDL_AtomicInt       back;   /* set when Hold has come back */
    Scene3dSharedEntry *entry;
    bool                built;
} Drawer;

static int SDLCALL drawerMain(void *data) {
    Drawer *d = (Drawer *)data;
    bool build = false;
    while (SDL_GetAtomicInt(&d->go) == 0) {
        SDL_Delay(1);
    }
    d->entry = scene3dSharedTableHold(d->table, &s_device, 4, &build);
    if (build) {
        SDL_AddAtomicInt(d->builds, 1);
        /* Long enough for the other to find it under way. */
        SDL_Delay(60);
        scene3dSharedTablePublish(d->table, d->entry, &s_setB, true);
        d->built = true;
    }
    SDL_SetAtomicInt(&d->back, 1);
    return 0;
}

static SDL_Thread *drawerStart(Drawer *d, Scene3dSharedTable *t,
                               SDL_AtomicInt *builds) {
    SDL_zerop(d);
    d->table = t;
    d->builds = builds;
    return SDL_CreateThread(drawerMain, "shared table drawer", d);
}

/* Waits up to a second for d's Hold to come back. */
static bool drawerBack(Drawer *d) {
    for (int i = 0; i < 1000 && SDL_GetAtomicInt(&d->back) == 0; i++) {
        SDL_Delay(1);
    }
    return SDL_GetAtomicInt(&d->back) != 0;
}

/* Two drawers asking at once: one makes the set, the other waits for it,
 * and both hold the one entry. */
int run_scene3d_shared_table_one_build(void) {
    Scene3dSharedTable t = {0};
    SDL_AtomicInt builds;
    Drawer a, b;
    SDL_SetAtomicInt(&builds, 0);
    SDL_Thread *ta = drawerStart(&a, &t, &builds);
    SDL_Thread *tb = drawerStart(&b, &t, &builds);
    UT_ASSERT(ta != NULL && tb != NULL);
    SDL_SetAtomicInt(&a.go, 1);
    SDL_SetAtomicInt(&b.go, 1);
    SDL_WaitThread(ta, NULL);
    SDL_WaitThread(tb, NULL);
    UT_ASSERT(SDL_GetAtomicInt(&builds) == 1);
    UT_ASSERT(a.entry != NULL && a.entry == b.entry);
    UT_ASSERT(a.entry->built == &s_setB);
    UT_ASSERT(a.entry->holders == 2);
    UT_ASSERT(scene3dSharedTableMade(&t, &s_device, 4));
    UT_ASSERT(!scene3dSharedTableBuilding(&t, &s_device, 4));
    /* Another sample count is another entry. */
    UT_ASSERT(!scene3dSharedTableMade(&t, &s_device, 1));
    /* The preparation, asking now, finds them made. */
    Scene3dSharedEntry *e = NULL;
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &e) ==
              SCENE3D_SHARED_MADE);
    UT_ASSERT(e == NULL);
    /* The last drawer to go hands the entry back to be let go of. */
    UT_ASSERT(scene3dSharedTableLetGo(&t, a.entry) == NULL);
    Scene3dSharedEntry *idle = scene3dSharedTableLetGo(&t, b.entry);
    UT_ASSERT(idle == b.entry);
    UT_ASSERT(!scene3dSharedTableMade(&t, &s_device, 4));
    SDL_free(idle);
    tableFree(&t);
    return 0;
}

/* The preparation registers its making at once: a drawer made meanwhile
 * waits for it and makes nothing, a second claim waits too, and both get
 * the preparation's set. */
int run_scene3d_shared_table_claim_first(void) {
    Scene3dSharedTable t = {0};
    SDL_AtomicInt builds;
    Drawer d;
    Scene3dSharedEntry *mine = NULL, *other = NULL;
    SDL_SetAtomicInt(&builds, 0);
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &mine) ==
              SCENE3D_SHARED_BUILD);
    UT_ASSERT(mine != NULL && mine->holders == 0);
    UT_ASSERT(scene3dSharedTableBuilding(&t, &s_device, 4));
    UT_ASSERT(!scene3dSharedTableMade(&t, &s_device, 4));
    SDL_Thread *td = drawerStart(&d, &t, &builds);
    UT_ASSERT(td != NULL);
    SDL_SetAtomicInt(&d.go, 1);
    /* The drawer waits: it has not come back, and made nothing. */
    SDL_Delay(80);
    UT_ASSERT(SDL_GetAtomicInt(&d.back) == 0);
    UT_ASSERT(SDL_GetAtomicInt(&builds) == 0);
    /* A second claim (a second window, say) waits rather than making. */
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &other) ==
              SCENE3D_SHARED_WAIT);
    UT_ASSERT(other == mine);
    UT_ASSERT(scene3dSharedTableWait(&t, other, 5) ==
              SCENE3D_SHARED_WAITING);
    /* How far the making has got is there for those waiting. */
    SDL_SetAtomicInt(&mine->made, 400);
    UT_ASSERT(SDL_GetAtomicInt(&other->made) == 400);
    scene3dSharedTablePublish(&t, mine, &s_setA, true);
    UT_ASSERT(drawerBack(&d));
    SDL_WaitThread(td, NULL);
    UT_ASSERT(!d.built);
    UT_ASSERT(SDL_GetAtomicInt(&builds) == 0);
    UT_ASSERT(d.entry == mine && mine->built == &s_setA);
    UT_ASSERT(scene3dSharedTableWait(&t, other, 5) == SCENE3D_SHARED_THERE);
    UT_ASSERT(SDL_GetAtomicInt(&mine->made) == 1000);
    /* The claim lets go; the drawer still holds it. */
    UT_ASSERT(scene3dSharedTableLetGo(&t, other) == NULL);
    UT_ASSERT(scene3dSharedTableMade(&t, &s_device, 4));
    Scene3dSharedEntry *idle = scene3dSharedTableLetGo(&t, d.entry);
    UT_ASSERT(idle == mine);
    SDL_free(idle);
    tableFree(&t);
    return 0;
}

/* The preparation stopped before it finished: the drawer waiting for it
 * wakes and makes the set itself, and a claim waiting for it is told to
 * ask again. */
int run_scene3d_shared_table_dropped(void) {
    Scene3dSharedTable t = {0};
    SDL_AtomicInt builds;
    Drawer d;
    Scene3dSharedEntry *mine = NULL, *waiting = NULL;
    SDL_SetAtomicInt(&builds, 0);
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &mine) ==
              SCENE3D_SHARED_BUILD);
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &waiting) ==
              SCENE3D_SHARED_WAIT);
    SDL_Thread *td = drawerStart(&d, &t, &builds);
    UT_ASSERT(td != NULL);
    SDL_SetAtomicInt(&d.go, 1);
    SDL_Delay(40);
    UT_ASSERT(SDL_GetAtomicInt(&d.back) == 0);
    scene3dSharedTablePublish(&t, mine, NULL, false);
    /* Given up: the claim is told so (the entry stays while it holds it). */
    UT_ASSERT(scene3dSharedTableWait(&t, waiting, 5) ==
              SCENE3D_SHARED_DROPPED);
    UT_ASSERT(scene3dSharedTableLetGo(&t, waiting) == NULL);
    SDL_WaitThread(td, NULL);
    UT_ASSERT(d.built);
    UT_ASSERT(SDL_GetAtomicInt(&builds) == 1);
    UT_ASSERT(d.entry != NULL && d.entry->built == &s_setB);
    UT_ASSERT(scene3dSharedTableMade(&t, &s_device, 4));
    Scene3dSharedEntry *idle = scene3dSharedTableLetGo(&t, d.entry);
    UT_ASSERT(idle == d.entry);
    SDL_free(idle);
    tableFree(&t);
    return 0;
}

/* A making that could not make the set: those waiting wake with nothing,
 * nobody makes it again, and the table is left empty. */
int run_scene3d_shared_table_failed(void) {
    Scene3dSharedTable t = {0};
    SDL_AtomicInt builds;
    Drawer d;
    Scene3dSharedEntry *mine = NULL, *waiting = NULL;
    SDL_SetAtomicInt(&builds, 0);
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &mine) ==
              SCENE3D_SHARED_BUILD);
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &waiting) ==
              SCENE3D_SHARED_WAIT);
    SDL_Thread *td = drawerStart(&d, &t, &builds);
    UT_ASSERT(td != NULL);
    SDL_SetAtomicInt(&d.go, 1);
    SDL_Delay(40);
    scene3dSharedTablePublish(&t, mine, NULL, true);
    SDL_WaitThread(td, NULL);
    UT_ASSERT(d.entry == NULL);
    UT_ASSERT(!d.built);
    UT_ASSERT(SDL_GetAtomicInt(&builds) == 0);
    UT_ASSERT(scene3dSharedTableWait(&t, waiting, 5) ==
              SCENE3D_SHARED_FAILED);
    /* The last holder frees it; nothing is handed back. */
    UT_ASSERT(scene3dSharedTableLetGo(&t, waiting) == NULL);
    UT_ASSERT(!scene3dSharedTableMade(&t, &s_device, 4));
    UT_ASSERT(!scene3dSharedTableBuilding(&t, &s_device, 4));
    UT_ASSERT(t.list == NULL);
    tableFree(&t);
    return 0;
}

/* A kept key keeps a made entry nothing holds until it is no longer kept,
 * and a drawer let go of on a kept key leaves it there. */
int run_scene3d_shared_table_kept(void) {
    Scene3dSharedTable t = {0};
    Scene3dSharedEntry *mine = NULL, *idle[SCENE3D_SHARED_KEPT_MAX];
    bool build = true;
    UT_ASSERT(scene3dSharedTableKeep(&t, &s_device, true, idle,
                                     SCENE3D_SHARED_KEPT_MAX) == 0);
    UT_ASSERT(scene3dSharedTableClaim(&t, &s_device, 4, &mine) ==
              SCENE3D_SHARED_BUILD);
    scene3dSharedTablePublish(&t, mine, &s_setA, true);
    /* Held by nothing, there for the first drawer. */
    Scene3dSharedEntry *e = scene3dSharedTableHold(&t, &s_device, 4, &build);
    UT_ASSERT(e == mine && !build && e->holders == 1);
    UT_ASSERT(scene3dSharedTableLetGo(&t, e) == NULL);
    UT_ASSERT(scene3dSharedTableMade(&t, &s_device, 4));
    /* No longer kept: handed back to be let go of. */
    UT_ASSERT(scene3dSharedTableKeep(&t, &s_device, false, idle,
                                     SCENE3D_SHARED_KEPT_MAX) == 1);
    UT_ASSERT(idle[0] == mine);
    UT_ASSERT(!scene3dSharedTableMade(&t, &s_device, 4));
    SDL_free(idle[0]);
    tableFree(&t);
    return 0;
}

/* A device found lost by one drawer is lost for every entry of its device,
 * whatever their sample count, and for no other device. */
int run_scene3d_shared_table_lost(void) {
    static int s_other;
    Scene3dSharedTable t = {0};
    Scene3dSharedEntry *four = NULL, *one = NULL, *other = NULL;
    bool build = false;
    four = scene3dSharedTableHold(&t, &s_device, 4, &build);
    UT_ASSERT(four != NULL && build);
    scene3dSharedTablePublish(&t, four, &s_setA, true);
    one = scene3dSharedTableHold(&t, &s_device, 1, &build);
    UT_ASSERT(one != NULL && build);
    scene3dSharedTablePublish(&t, one, &s_setB, true);
    other = scene3dSharedTableHold(&t, &s_other, 4, &build);
    UT_ASSERT(other != NULL && build);
    scene3dSharedTablePublish(&t, other, &s_setA, true);
    UT_ASSERT(!scene3dSharedEntryLost(four));
    UT_ASSERT(!scene3dSharedEntryLost(one));
    UT_ASSERT(!scene3dSharedEntryLost(NULL));

    scene3dSharedTableMarkLost(&t, &s_device);
    UT_ASSERT(scene3dSharedEntryLost(four));
    UT_ASSERT(scene3dSharedEntryLost(one));
    UT_ASSERT(!scene3dSharedEntryLost(other));
    /* A drawer made after on the same device holds the same entry, lost. */
    Scene3dSharedEntry *again = scene3dSharedTableHold(&t, &s_device, 4, &build);
    UT_ASSERT(again == four && !build && scene3dSharedEntryLost(again));
    UT_ASSERT(scene3dSharedTableLetGo(&t, again) == NULL);

    SDL_free(scene3dSharedTableLetGo(&t, four));
    SDL_free(scene3dSharedTableLetGo(&t, one));
    SDL_free(scene3dSharedTableLetGo(&t, other));
    tableFree(&t);
    return 0;
}
