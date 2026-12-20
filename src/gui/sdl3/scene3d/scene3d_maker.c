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
 *Filename:      scene3d_maker.c
 *Purpose:
 *  See scene3d_maker.h.
 *********************************************************/

#include "scene3d_maker.h"

struct Scene3dMaker {
  SDL_Thread       *thread;
  SDL_AtomicInt     done;     /* 1 once made holds the making's result */
  SDL_AtomicInt     callOff;  /* 1 once given up */
  Scene3dMakerMake  make;
  Scene3dMakerDrop  drop;
  void             *arg;      /* the maker's own copy */
  void             *made;
  Scene3dMaker     *next;     /* on the given-up list */
  Scene3dMaker     *nextLive; /* on the list of every maker not yet freed */
};

/* The given-up makers whose results are still to be let go of, and every
 * maker not yet freed, given up or not; touched on the window's thread
 * only. */
static Scene3dMaker *s_givenUp = NULL;
static Scene3dMaker *s_live = NULL;

static int SDLCALL makerMain(void *data) {
  Scene3dMaker *m = (Scene3dMaker *)data;
  m->made = m->make(m->arg, &m->callOff);
  SDL_SetAtomicInt(&m->done, 1);
  return 0;
}

static void makerFree(Scene3dMaker *m) {
  for (Scene3dMaker **link = &s_live; *link != NULL; link = &(*link)->nextLive) {
    if (*link == m) {
      *link = m->nextLive;
      break;
    }
  }
  SDL_free(m->arg);
  SDL_free(m);
}

/* Waits for m's thread, lets go of what it made, and frees it. */
static void makerEnd(Scene3dMaker *m) {
  if (m->thread != NULL) {
    SDL_WaitThread(m->thread, NULL);
    m->thread = NULL;
  }
  if (m->made != NULL && m->drop != NULL) {
    m->drop(m->made, m->arg);
  }
  makerFree(m);
}

Scene3dMaker *scene3dMakerStart(const char *name, Scene3dMakerMake make,
                                Scene3dMakerDrop drop, const void *arg,
                                size_t argSize) {
  if (make == NULL) {
    return NULL;
  }
  if (scene3dMakerCollect() >= SCENE3D_MAKER_GIVEN_UP_MAX) {
    return NULL;
  }
  Scene3dMaker *m = (Scene3dMaker *)SDL_calloc(1, sizeof *m);
  if (m == NULL) {
    return NULL;
  }
  m->arg = SDL_malloc(argSize > 0 ? argSize : 1);
  if (m->arg == NULL) {
    SDL_free(m);
    return NULL;
  }
  if (arg != NULL && argSize > 0) {
    SDL_memcpy(m->arg, arg, argSize);
  }
  m->make = make;
  m->drop = drop;
  m->nextLive = s_live;
  s_live = m;
  SDL_SetAtomicInt(&m->done, 0);
  SDL_SetAtomicInt(&m->callOff, 0);
  m->thread = SDL_CreateThread(makerMain, name != NULL ? name : "3D maker", m);
  if (m->thread == NULL) {
    /* No thread to be had: made here and now. */
    makerMain(m);
  }
  return m;
}

bool scene3dMakerDone(const Scene3dMaker *m) {
  return m != NULL && SDL_GetAtomicInt((SDL_AtomicInt *)&m->done) != 0;
}

void *scene3dMakerArg(Scene3dMaker *m) {
  return m != NULL ? m->arg : NULL;
}

void *scene3dMakerTake(Scene3dMaker *m) {
  if (m == NULL) {
    return NULL;
  }
  if (m->thread != NULL) {
    SDL_WaitThread(m->thread, NULL);
    m->thread = NULL;
  }
  void *made = m->made;
  makerFree(m);
  return made;
}

void scene3dMakerGiveUp(Scene3dMaker *m) {
  if (m == NULL) {
    return;
  }
  SDL_SetAtomicInt(&m->callOff, 1);
  if (scene3dMakerDone(m)) {
    makerEnd(m);
    return;
  }
  m->next = s_givenUp;
  s_givenUp = m;
}

int scene3dMakerCollect(void) {
  int running = 0;
  Scene3dMaker **link = &s_givenUp;
  while (*link != NULL) {
    Scene3dMaker *m = *link;
    if (scene3dMakerDone(m)) {
      *link = m->next;
      makerEnd(m);
    } else {
      running++;
      link = &m->next;
    }
  }
  return running;
}

void scene3dMakerWaitAll(void) {
  /* An owner's maker still running is waited for too, so that no making is
     under way once this returns; the owner takes what it made as before. */
  for (Scene3dMaker *m = s_live; m != NULL; m = m->nextLive) {
    if (m->thread != NULL) {
      SDL_WaitThread(m->thread, NULL);
      m->thread = NULL;
    }
  }
  while (s_givenUp != NULL) {
    Scene3dMaker *m = s_givenUp;
    s_givenUp = m->next;
    makerEnd(m);
  }
}
