/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Bot pool tracker lookup
 *Filename:      bot_pool_resolver.c
 *Purpose:
 *  See bot_pool_resolver.h.
 *********************************************************/

#include <string.h>

#include <SDL3/SDL.h>

#include "bot_pool_resolver.h"

struct BotPoolResolver {
    char          host[256];
    uint16_t      port;
    SDL_Mutex    *lock;
    SDL_AtomicInt stop;
    /* Under lock. */
    bool          have;
    BoloAddr      addr;
    bool          failed;
    /* Two owners: the thread and the caller. The last to let go frees. */
    SDL_AtomicInt refs;
};

static void resolverRelease(BotPoolResolver *r) {
    if (SDL_AddAtomicInt(&r->refs, -1) == 1) {
        SDL_DestroyMutex(r->lock);
        SDL_free(r);
    }
}

static int SDLCALL resolverThread(void *arg) {
    BotPoolResolver *r = (BotPoolResolver *)arg;
    while (SDL_GetAtomicInt(&r->stop) == 0) {
        BoloAddr a;
        uint32_t waitMs, slept = 0;
        bool ok = bolo_resolve_addr(r->host, r->port, AF_INET, &a) == 0 &&
                  boloAddrIsV4(&a);
        SDL_LockMutex(r->lock);
        if (ok) {
            r->addr = a;
            r->have = true;
        }
        r->failed = !ok;
        SDL_UnlockMutex(r->lock);
        waitMs = ok ? BOT_POOL_RESOLVE_EVERY_MS : BOT_POOL_RESOLVE_RETRY_MS;
        while (slept < waitMs && SDL_GetAtomicInt(&r->stop) == 0) {
            SDL_Delay(100);
            slept += 100;
        }
    }
    resolverRelease(r);
    return 0;
}

BotPoolResolver *botPoolResolverStart(const char *host, uint16_t port) {
    BotPoolResolver *r;
    SDL_Thread *t;
    if (host == NULL || host[0] == '\0' || strlen(host) >= sizeof(r->host)) {
        return NULL;
    }
    r = (BotPoolResolver *)SDL_calloc(1, sizeof(*r));
    if (r == NULL) return NULL;
    SDL_strlcpy(r->host, host, sizeof(r->host));
    r->port = port;
    r->lock = SDL_CreateMutex();
    if (r->lock == NULL) {
        SDL_free(r);
        return NULL;
    }
    SDL_SetAtomicInt(&r->refs, 2);
    t = SDL_CreateThread(resolverThread, "BotPoolDns", r);
    if (t == NULL) {
        SDL_DestroyMutex(r->lock);
        SDL_free(r);
        return NULL;
    }
    SDL_DetachThread(t);
    return r;
}

bool botPoolResolverGet(BotPoolResolver *r, BoloAddr *out, bool *failed) {
    bool have;
    if (r == NULL || out == NULL) return false;
    SDL_LockMutex(r->lock);
    have = r->have;
    if (have) *out = r->addr;
    if (failed != NULL) *failed = r->failed;
    SDL_UnlockMutex(r->lock);
    return have;
}

void botPoolResolverStop(BotPoolResolver *r) {
    if (r == NULL) return;
    SDL_SetAtomicInt(&r->stop, 1);
    resolverRelease(r);
}
