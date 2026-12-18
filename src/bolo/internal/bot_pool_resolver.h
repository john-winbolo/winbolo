/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Bot pool tracker lookup
 *Filename:      bot_pool_resolver.h
 *Purpose:
 *  The address of the bot pool's tracker (bot_host_pool.h),
 *  looked up on a thread of its own: once at the start and
 *  again every few minutes, so neither the server tick nor
 *  the Bot Host's bot loop waits on a name lookup. The
 *  pool is IPv4, so only an IPv4 address is taken.
 *********************************************************/

#ifndef BOT_POOL_RESOLVER_H
#define BOT_POOL_RESOLVER_H

#include <stdbool.h>
#include <stdint.h>

#include "bolo_addr.h"

/* The name is looked up again this often, and this soon after a lookup
 * that failed. */
#define BOT_POOL_RESOLVE_EVERY_MS 300000u
#define BOT_POOL_RESOLVE_RETRY_MS 30000u

typedef struct BotPoolResolver BotPoolResolver;

/* Start looking up host. NULL when the thread cannot be started. */
BotPoolResolver *botPoolResolverStart(const char *host, uint16_t port);
/* The last address found: true with *out set when there is one. A lookup
 * that fails keeps the last address; *failed (may be NULL) says whether
 * the last lookup failed. Never waits on a lookup. */
bool botPoolResolverGet(BotPoolResolver *r, BoloAddr *out, bool *failed);
/* No more lookups. The thread ends by itself, also when it is inside a
 * lookup now; r must not be used again. */
void botPoolResolverStop(BotPoolResolver *r);

#endif /* BOT_POOL_RESOLVER_H */
