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
 * The maker of 3D views on threads of their own
 * (scene3d_maker.c), driven by plain functions and a
 * plain thread in place of the GPU: what is made is taken
 * by its owner; a maker given up is never waited for and
 * what it made is let go of once, after its thread ends;
 * the making reads its own copy of what it was given, so
 * an owner freed meanwhile is never read; given-up makers
 * still running hold back new ones past the limit; and
 * waiting for all of them leaves no making under way.
 *********************************************************/

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "scene3d/scene3d_maker.h"

/* What a making is given: a value to hand back, and a latch it waits on
 * until the test lets it go. */
typedef struct {
    int            value;
    SDL_AtomicInt *latch;    /* 0: wait; 1: go on. NULL: no wait */
    SDL_AtomicInt *sawOff;   /* set where callOff was seen set */
} MakeArg;

/* What a making made: the value it read from its own copy. */
typedef struct {
    int value;
} Made;

static SDL_AtomicInt s_drops;

static void *testMake(void *arg, SDL_AtomicInt *callOff) {
    MakeArg *a = (MakeArg *)arg;
    if (a->latch != NULL) {
        while (SDL_GetAtomicInt(a->latch) == 0) {
            SDL_Delay(1);
        }
    }
    if (a->sawOff != NULL && SDL_GetAtomicInt(callOff) != 0) {
        SDL_SetAtomicInt(a->sawOff, 1);
    }
    Made *m = (Made *)SDL_malloc(sizeof *m);
    if (m != NULL) {
        m->value = a->value;
    }
    return m;
}

static void testDrop(void *made, void *arg) {
    (void)arg;
    SDL_AddAtomicInt(&s_drops, 1);
    SDL_free(made);
}

/* Waits up to two seconds for m to be done. */
static bool waitDone(Scene3dMaker *m) {
    for (int i = 0; i < 2000 && !scene3dMakerDone(m); i++) {
        SDL_Delay(1);
    }
    return scene3dMakerDone(m);
}

/* Collects until no given-up maker is running, up to two seconds. */
static int collectAll(void) {
    int running = scene3dMakerCollect();
    for (int i = 0; i < 2000 && running > 0; i++) {
        SDL_Delay(1);
        running = scene3dMakerCollect();
    }
    return running;
}

/* The owner takes what was made, made from the maker's copy of arg: the
 * owner's own changed after the start is not read. */
int run_scene3d_maker_take(void) {
    SDL_AtomicInt latch;
    SDL_SetAtomicInt(&latch, 0);
    SDL_SetAtomicInt(&s_drops, 0);
    MakeArg a = {7, &latch, NULL};
    Scene3dMaker *m = scene3dMakerStart("maker test", testMake, testDrop, &a,
                                        sizeof a);
    UT_ASSERT(m != NULL);
    a.value = 99;
    UT_ASSERT(!scene3dMakerDone(m));
    SDL_SetAtomicInt(&latch, 1);
    UT_ASSERT(waitDone(m));
    Made *made = (Made *)scene3dMakerTake(m);
    UT_ASSERT(made != NULL);
    UT_ASSERT(made->value == 7);
    SDL_free(made);
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 0);
    UT_ASSERT(scene3dMakerCollect() == 0);
    /* Nothing is a no-op. */
    UT_ASSERT(scene3dMakerTake(NULL) == NULL);
    scene3dMakerGiveUp(NULL);
    UT_ASSERT(!scene3dMakerDone(NULL));
    return 0;
}

/* A maker given up while it runs: the give-up does not wait, the making
 * sees callOff, the owner's memory is freed at once and never read, and
 * what it made is let go of once, after its thread has ended. */
int run_scene3d_maker_give_up_running(void) {
    SDL_AtomicInt latch, sawOff;
    SDL_SetAtomicInt(&latch, 0);
    SDL_SetAtomicInt(&sawOff, 0);
    SDL_SetAtomicInt(&s_drops, 0);
    MakeArg *owner = (MakeArg *)SDL_malloc(sizeof *owner);
    UT_ASSERT(owner != NULL);
    owner->value = 3;
    owner->latch = &latch;
    owner->sawOff = &sawOff;
    Scene3dMaker *m = scene3dMakerStart("maker test", testMake, testDrop,
                                        owner, sizeof *owner);
    UT_ASSERT(m != NULL);
    Uint64 before = SDL_GetTicksNS();
    scene3dMakerGiveUp(m);
    /* Never waited for: the making is still held at its latch. */
    UT_ASSERT(SDL_GetTicksNS() - before < 500000000u);
    SDL_memset(owner, 0xdd, sizeof *owner);
    SDL_free(owner);
    UT_ASSERT(scene3dMakerCollect() == 1);
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 0);
    SDL_SetAtomicInt(&latch, 1);
    UT_ASSERT(collectAll() == 0);
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 1);
    UT_ASSERT(SDL_GetAtomicInt(&sawOff) == 1);
    /* Let go of once only. */
    UT_ASSERT(scene3dMakerCollect() == 0);
    scene3dMakerWaitAll();
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 1);
    return 0;
}

/* A maker given up once it is done: what it made is let go of at once. */
int run_scene3d_maker_give_up_done(void) {
    SDL_SetAtomicInt(&s_drops, 0);
    MakeArg a = {5, NULL, NULL};
    Scene3dMaker *m = scene3dMakerStart("maker test", testMake, testDrop, &a,
                                        sizeof a);
    UT_ASSERT(m != NULL);
    UT_ASSERT(waitDone(m));
    scene3dMakerGiveUp(m);
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 1);
    UT_ASSERT(scene3dMakerCollect() == 0);
    return 0;
}

/* Given-up makers still running hold back new ones past the limit, and an
 * owner reopened while an old one finishes starts once it has. */
int run_scene3d_maker_limit(void) {
    SDL_AtomicInt latches[SCENE3D_MAKER_GIVEN_UP_MAX];
    SDL_SetAtomicInt(&s_drops, 0);
    for (int i = 0; i < SCENE3D_MAKER_GIVEN_UP_MAX; i++) {
        SDL_SetAtomicInt(&latches[i], 0);
        MakeArg a = {i, &latches[i], NULL};
        Scene3dMaker *m = scene3dMakerStart("maker test", testMake, testDrop,
                                            &a, sizeof a);
        UT_ASSERT(m != NULL);
        scene3dMakerGiveUp(m);
    }
    UT_ASSERT(scene3dMakerCollect() == SCENE3D_MAKER_GIVEN_UP_MAX);
    MakeArg next = {42, NULL, NULL};
    UT_ASSERT(scene3dMakerStart("maker test", testMake, testDrop, &next,
                                sizeof next) == NULL);
    /* One finishes: the next start collects it and goes ahead. */
    SDL_SetAtomicInt(&latches[0], 1);
    Scene3dMaker *m = NULL;
    for (int i = 0; i < 2000 && m == NULL; i++) {
        m = scene3dMakerStart("maker test", testMake, testDrop, &next,
                              sizeof next);
        if (m == NULL) SDL_Delay(1);
    }
    UT_ASSERT(m != NULL);
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 1);
    UT_ASSERT(waitDone(m));
    Made *made = (Made *)scene3dMakerTake(m);
    UT_ASSERT(made != NULL && made->value == 42);
    SDL_free(made);
    for (int i = 1; i < SCENE3D_MAKER_GIVEN_UP_MAX; i++) {
        SDL_SetAtomicInt(&latches[i], 1);
    }
    scene3dMakerWaitAll();
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == SCENE3D_MAKER_GIVEN_UP_MAX);
    UT_ASSERT(scene3dMakerCollect() == 0);
    return 0;
}

/* Lets a latch go after a moment, from a thread of its own. */
static int SDLCALL releaseLater(void *data) {
    SDL_Delay(30);
    SDL_SetAtomicInt((SDL_AtomicInt *)data, 1);
    return 0;
}

/* Waiting for all of them, as before the GPU device goes: given-up makers
 * are waited for and let go of, and an owner's maker still running is
 * waited for and still taken by its owner afterwards. Twice is harmless. */
int run_scene3d_maker_wait_all(void) {
    SDL_AtomicInt latchGone, latchOwned;
    SDL_SetAtomicInt(&latchGone, 0);
    SDL_SetAtomicInt(&latchOwned, 0);
    SDL_SetAtomicInt(&s_drops, 0);
    MakeArg gone = {1, &latchGone, NULL};
    MakeArg owned = {2, &latchOwned, NULL};
    Scene3dMaker *g = scene3dMakerStart("maker test", testMake, testDrop, &gone,
                                        sizeof gone);
    Scene3dMaker *o = scene3dMakerStart("maker test", testMake, testDrop,
                                        &owned, sizeof owned);
    UT_ASSERT(g != NULL && o != NULL);
    scene3dMakerGiveUp(g);
    SDL_Thread *t1 = SDL_CreateThread(releaseLater, "maker test latch",
                                      &latchGone);
    SDL_Thread *t2 = SDL_CreateThread(releaseLater, "maker test latch",
                                      &latchOwned);
    UT_ASSERT(t1 != NULL && t2 != NULL);
    scene3dMakerWaitAll();
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 1);
    UT_ASSERT(scene3dMakerDone(o));
    UT_ASSERT(scene3dMakerCollect() == 0);
    scene3dMakerWaitAll();
    Made *made = (Made *)scene3dMakerTake(o);
    UT_ASSERT(made != NULL && made->value == 2);
    SDL_free(made);
    SDL_WaitThread(t1, NULL);
    SDL_WaitThread(t2, NULL);
    UT_ASSERT(SDL_GetAtomicInt(&s_drops) == 1);
    return 0;
}
