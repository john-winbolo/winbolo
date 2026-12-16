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
 *Name:          Scene3D Maker
 *Filename:      scene3d_maker.h
 *Purpose:
 *  Something made on a thread of its own for an owner on
 *  the window's thread (a 3D view, whose shaders and
 *  pipelines take long enough to make that the window
 *  would stop for them), and what becomes of it when the
 *  owner stops wanting it before it is made.
 *
 *  The owner starts a maker with a copy of what the making
 *  reads (arg), kept by the maker, so nothing the owner
 *  frees is read on the thread. Once the maker is done the
 *  owner takes what it made (scene3dMakerTake). Or it gives
 *  the maker up (scene3dMakerGiveUp), which never waits: a
 *  maker still running goes on a list of given-up makers,
 *  and what it made is let go of (its drop function) by
 *  scene3dMakerCollect once its thread has ended.
 *  scene3dMakerWaitAll waits for every maker's thread and
 *  lets go of what the given-up ones made: called before
 *  the GPU device or renderer they made for goes.
 *
 *  At most SCENE3D_MAKER_GIVEN_UP_MAX given-up makers may
 *  still be running. While that many are, scene3dMakerStart
 *  starts none and the owner asks again on a later frame,
 *  so opening and closing a window over and over cannot
 *  pile up threads.
 *
 *  Every function is called on the window's thread; only
 *  the make function runs on the maker's own thread (or on
 *  the caller's, where no thread can be had). Nothing here
 *  knows of the GPU, so the unit tests drive it with plain
 *  functions.
 *********************************************************/

#ifndef SCENE3D_MAKER_H
#define SCENE3D_MAKER_H

#include <stdbool.h>
#include <stddef.h>

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCENE3D_MAKER_GIVEN_UP_MAX 2

typedef struct Scene3dMaker Scene3dMaker;

/* Makes the thing from arg, the maker's own copy, on the maker's thread.
 * callOff is set once the maker is given up: a long making may look at it
 * and stop early. Returns what it made, or NULL. */
typedef void *(*Scene3dMakerMake)(void *arg, SDL_AtomicInt *callOff);
/* Lets go of what a given-up maker made (never NULL), on the window's
 * thread. arg is the maker's copy, as the making left it. */
typedef void (*Scene3dMakerDrop)(void *made, void *arg);

/* Starts a maker; arg's argSize bytes are copied first. NULL, with nothing
 * started, while SCENE3D_MAKER_GIVEN_UP_MAX given-up makers are still
 * running or where there is no memory: the caller asks again later. */
Scene3dMaker *scene3dMakerStart(const char *name, Scene3dMakerMake make,
                                Scene3dMakerDrop drop, const void *arg,
                                size_t argSize);
/* Whether the making has ended, so that Take does not wait. */
bool scene3dMakerDone(const Scene3dMaker *m);
/* The maker's copy of arg, which the making may have written to: read once
 * it is done and before Take. */
void *scene3dMakerArg(Scene3dMaker *m);
/* Waits for the maker's thread (at once once it is done), frees the maker
 * and hands back what it made, which is the caller's from then on. */
void *scene3dMakerTake(Scene3dMaker *m);
/* The owner no longer wants it: callOff is set, and what it made is let go
 * of now where it is done, or by Collect or WaitAll once it is. NULL is
 * nothing. */
void scene3dMakerGiveUp(Scene3dMaker *m);
/* Lets go of the given-up makers whose making has ended. Returns how many
 * are still running. Cheap: for every frame. */
int scene3dMakerCollect(void);
/* Waits for every maker's thread, an owner's as well as the given-up ones,
 * and lets go of what the given-up ones made: once it returns, no making
 * is under way. An owner's maker is still taken with scene3dMakerTake. */
void scene3dMakerWaitAll(void);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_MAKER_H */
