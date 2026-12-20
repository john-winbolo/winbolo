/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The game's side of the relay (bothost_child.h): the sandboxed child has
 * no network, so the game sends and receives its datagrams for it.
 *
 * Two threads:
 *   - the reader takes the child's frames. OPEN makes a real UDP socket
 *     for one of the child's sockets, SEND sends a datagram from it, but
 *     only to the server the game knows (another address is refused and
 *     counted, with one log line), CLOSE marks the socket to close; what
 *     the child sends over BOT_HOST_RELAY_MAX_BYTES_PER_SEC is dropped
 *     and counted;
 *   - the poller waits on the open sockets (5 ms at a time), passes on
 *     each datagram from the server as a RECV frame and drops the rest,
 *     and closes the marked sockets. Only it closes sockets, so no socket
 *     closes while it waits on it.
 * The reader ends when the child's end of the pipe closes (the child
 * ended or was killed) or, at its next frame, when told to stop; the poller
 * ends when told to, or when a write to the child fails.
 *
 * A frame that fails its checks ends the reader on purpose: only a broken
 * or compromised child sends one. The child then blocks on its next pipe
 * write and the server times its bots out, and the counts at the stop say
 * so. Do not change this to skip the frame: after a bad header the rest
 * of the stream cannot be framed again.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bothost_child.h"
#include "platform_net.h"
#include "../common/wb_log.h"

/* One line on stderr and in the log file (wb_log_console). */
#define HOST_WARN(...)   WB_CONSOLE_WARN(WB_LOG_CAT_NET, __VA_ARGS__)
#define HOST_ERROR(...)  WB_CONSOLE_ERROR(WB_LOG_CAT_NET, __VA_ARGS__)

#ifndef _WIN32
#include <poll.h>
#endif

#ifdef _WIN32
#include <mstcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#endif

enum { SLOT_FREE = 0, SLOT_OPEN, SLOT_CLOSING };

typedef struct {
    int           state;
    bolo_socket_t sock;
} RelaySlot;

struct BotHostRelay {
    BotHostChildProc *proc;
    uint32_t          serverIp;   /* network order */
    uint16_t          serverPort; /* network order */
    SDL_Mutex        *lock;
    RelaySlot         slots[BOT_HOST_RELAY_MAX_SOCKS];
    SDL_Thread       *reader;
    SDL_Thread       *poller;
    SDL_AtomicInt     stop;
    SDL_AtomicInt     toServer;
    SDL_AtomicInt     fromServer;
    SDL_AtomicInt     refused;
    SDL_AtomicInt     refusedSaid;  /* the one log line was written */
    SDL_AtomicInt     overLimit;    /* dropped: over the bytes a second */
    bool              failed;       /* a thread did not start */
    BotHostRelayRate  rate;         /* the reader's only */
    /* Each relay's own buffers (two relays can run at once: a stopped
     * child's, kept until it ended, and the new child's). In the relay,
     * which is on the heap, not on the threads' stacks. */
    uint8_t body[BOT_HOST_RELAY_ADDR + BOT_HOST_RELAY_MAX_DATAGRAM]; /* reader */
    uint8_t recvBuf[BOT_HOST_RELAY_MAX_DATAGRAM];                    /* poller */
    uint8_t frame[BOT_HOST_RELAY_MAX_FRAME];                         /* poller */
};

static bolo_socket_t relayOpenSocket(void) {
    struct sockaddr_in a;
    bolo_socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    u_long nb = 1;
#endif
    if (s == BOLO_INVALID_SOCKET) return s;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = 0;
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
        closesocket(s);
        return BOLO_INVALID_SOCKET;
    }
#ifdef _WIN32
    ioctlsocket(s, FIONBIO, &nb);
    {
        /* An ICMP "port unreachable" must not end the receives. */
        BOOL off = FALSE;
        DWORD got = 0;
        (void)WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), NULL, 0,
                       &got, NULL, NULL);
    }
#else
    (void)fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
#endif
    return s;
}

static void relayRefused(BotHostRelay *r, const char *what) {
    SDL_AddAtomicInt(&r->refused, 1);
    /* Both threads come here: only the first writes the line. */
    if (SDL_CompareAndSwapAtomicInt(&r->refusedSaid, 0, 1)) {
        HOST_WARN("[bothost] the relay refused the child's %s (not the "
                  "game's server); it says this once", what);
    }
}

static int SDLCALL relayReaderFn(void *arg) {
    BotHostRelay *r = (BotHostRelay *)arg;
    uint8_t hdr[BOT_HOST_RELAY_HDR];
    uint8_t *body = r->body;
    for (;;) {
        uint8_t type, id;
        uint16_t len;
        /* After botHostRelayStop the poller has ended, so no CLOSING slot
         * becomes FREE again; frames still buffered in the pipe are not
         * worth reading, and each OPEN on such a slot would wait below. */
        if (SDL_GetAtomicInt(&r->stop)) break;
        if (!botHostChildRelayRead(r->proc, hdr, sizeof(hdr))) break;
        if (!botHostRelayParseHeader(hdr, &type, &id, &len)) {
            HOST_ERROR("[bothost] the relay got a bad frame from the "
                       "child: it stops");
            break;
        }
        if (len > 0 && !botHostChildRelayRead(r->proc, body, len)) break;
        if (type == BOT_HOST_RELAY_OPEN) {
            int waited = 0;
            bolo_socket_t s;
            /* The poller may still close the slot's old socket. */
            for (;;) {
                int st;
                SDL_LockMutex(r->lock);
                st = r->slots[id].state;
                SDL_UnlockMutex(r->lock);
                if (st != SLOT_CLOSING || waited >= 100 ||
                    SDL_GetAtomicInt(&r->stop)) {
                    break;
                }
                SDL_Delay(1);
                waited++;
            }
            if (SDL_GetAtomicInt(&r->stop)) break;
            SDL_LockMutex(r->lock);
            if (r->slots[id].state != SLOT_FREE) {
                /* Opened twice, or still closing: refused. Only the
                 * poller closes a socket, so none closes while the poller
                 * waits on it. */
                SDL_UnlockMutex(r->lock);
                relayRefused(r, "second open of one socket");
                continue;
            }
            SDL_UnlockMutex(r->lock);
            s = relayOpenSocket();
            SDL_LockMutex(r->lock);
            r->slots[id].sock = s;
            r->slots[id].state = s != BOLO_INVALID_SOCKET ? SLOT_OPEN
                                                           : SLOT_FREE;
            SDL_UnlockMutex(r->lock);
        } else if (type == BOT_HOST_RELAY_CLOSE) {
            SDL_LockMutex(r->lock);
            if (r->slots[id].state == SLOT_OPEN) {
                r->slots[id].state = SLOT_CLOSING;
            }
            SDL_UnlockMutex(r->lock);
        } else if (type == BOT_HOST_RELAY_SEND) {
            uint32_t ip;
            uint16_t port;
            const uint8_t *data;
            size_t n;
            bolo_socket_t s = BOLO_INVALID_SOCKET;
            if (!botHostRelayParseBody(body, len, &ip, &port, &data, &n)) {
                continue;
            }
            if (ip != r->serverIp || port != r->serverPort) {
                relayRefused(r, "datagram to another address");
                continue;
            }
            if (!botHostRelayRateTake(&r->rate, (uint32_t)SDL_GetTicks(), n,
                                      BOT_HOST_RELAY_MAX_BYTES_PER_SEC)) {
                /* Over the limit: dropped, as a full network would drop
                 * it. The first one says so once; the stop gives the
                 * count. */
                if (SDL_AddAtomicInt(&r->overLimit, 1) == 0) {
                    HOST_WARN("[bothost] the relay drops the child's "
                              "datagrams over %u bytes a second; it "
                              "says this once",
                              (unsigned)BOT_HOST_RELAY_MAX_BYTES_PER_SEC);
                }
                continue;
            }
            SDL_LockMutex(r->lock);
            if (r->slots[id].state == SLOT_OPEN) s = r->slots[id].sock;
            if (s != BOLO_INVALID_SOCKET) {
                struct sockaddr_in to;
                memset(&to, 0, sizeof(to));
                to.sin_family = AF_INET;
                to.sin_addr.s_addr = ip;
                to.sin_port = port;
                /* Under the lock, so the poller cannot close it now. */
                (void)sendto(s, (const char *)data, (int)n, 0,
                             (const struct sockaddr *)&to, sizeof(to));
                SDL_AddAtomicInt(&r->toServer, 1);
            }
            SDL_UnlockMutex(r->lock);
        }
        /* A RECV from the child is not valid: ignored. */
    }
    return 0;
}

static int SDLCALL relayPollerFn(void *arg) {
    BotHostRelay *r = (BotHostRelay *)arg;
    uint8_t *buf = r->recvBuf;
    uint8_t *frame = r->frame;
    const size_t bufSize = sizeof(r->recvBuf);
    const size_t frameSize = sizeof(r->frame);
    while (!SDL_GetAtomicInt(&r->stop)) {
#ifdef _WIN32
        /* Windows' fd_set is a list of sockets, so any socket fits. */
        fd_set rd;
        struct timeval tv;
        bolo_socket_t maxFd = 0;
#else
        /* poll, not select: a descriptor at FD_SETSIZE or above is not
         * valid in an fd_set. */
        struct pollfd pfd[BOT_HOST_RELAY_MAX_SOCKS];
#endif
        bolo_socket_t socks[BOT_HOST_RELAY_MAX_SOCKS];
        int ids[BOT_HOST_RELAY_MAX_SOCKS];
        int n = 0, i, ready;

#ifdef _WIN32
        FD_ZERO(&rd);
#endif
        SDL_LockMutex(r->lock);
        for (i = 0; i < BOT_HOST_RELAY_MAX_SOCKS; i++) {
            if (r->slots[i].state == SLOT_CLOSING) {
                closesocket(r->slots[i].sock);
                r->slots[i].sock = BOLO_INVALID_SOCKET;
                r->slots[i].state = SLOT_FREE;
            } else if (r->slots[i].state == SLOT_OPEN) {
                socks[n] = r->slots[i].sock;
                ids[n] = i;
#ifdef _WIN32
                FD_SET(socks[n], &rd);
                if (socks[n] > maxFd) maxFd = socks[n];
#else
                pfd[n].fd = socks[n];
                pfd[n].events = POLLIN;
                pfd[n].revents = 0;
#endif
                n++;
            }
        }
        SDL_UnlockMutex(r->lock);
        if (n == 0) {
            SDL_Delay(5);
            continue;
        }
#ifdef _WIN32
        tv.tv_sec = 0;
        tv.tv_usec = 5000;
        ready = select((int)maxFd + 1, &rd, NULL, NULL, &tv);
#else
        ready = poll(pfd, (nfds_t)n, 5);
#endif
        if (ready <= 0) continue;
        for (i = 0; i < n; i++) {
#ifdef _WIN32
            if (!FD_ISSET(socks[i], &rd)) continue;
#else
            if ((pfd[i].revents & (POLLIN | POLLERR | POLLHUP)) == 0) {
                continue;
            }
#endif
            /* At most BOT_HOST_RELAY_RECV_PER_PASS from this socket now:
             * a flood from another address takes the refused branch each
             * time, and must not keep the poller here. The rest waits for
             * the next pass. */
            int taken;
            for (taken = 0; taken < BOT_HOST_RELAY_RECV_PER_PASS &&
                            !SDL_GetAtomicInt(&r->stop);
                 taken++) {
                struct sockaddr_in from;
                socklen_t fl = sizeof(from);
                int got = (int)recvfrom(socks[i], (char *)buf, (int)bufSize, 0,
                                        (struct sockaddr *)&from, &fl);
                size_t fn;
                if (got < 0) break;
                if (from.sin_addr.s_addr != r->serverIp ||
                    from.sin_port != r->serverPort) {
                    relayRefused(r, "datagram from another address");
                    continue;
                }
                fn = botHostRelayEncode(BOT_HOST_RELAY_RECV, (uint8_t)ids[i],
                                        from.sin_addr.s_addr, from.sin_port,
                                        buf, (size_t)got, frame, frameSize);
                if (fn == 0) continue;
                if (!botHostChildRelayWrite(r->proc, frame, fn)) {
                    /* The child is gone. */
                    return 0;
                }
                SDL_AddAtomicInt(&r->fromServer, 1);
            }
        }
    }
    return 0;
}

BotHostRelay *botHostRelayStart(BotHostChildProc *p, const char *serverHost,
                                uint16_t serverPort) {
    BotHostRelay *r;
    struct in_addr a;
    int i;
    if (p == NULL || !botHostChildHasRelay(p) || serverHost == NULL) {
        return NULL;
    }
    if (bolo_net_init() != 0) return NULL;
    if (inet_pton(AF_INET, serverHost, &a) != 1) {
        HOST_ERROR("[bothost] the relay needs the server's IPv4 "
                   "address, not %s", serverHost);
        return NULL;
    }
    r = (BotHostRelay *)calloc(1, sizeof(*r));
    if (r == NULL) return NULL;
    r->proc = p;
    r->serverIp = a.s_addr;
    r->serverPort = htons(serverPort);
    for (i = 0; i < BOT_HOST_RELAY_MAX_SOCKS; i++) {
        r->slots[i].sock = BOLO_INVALID_SOCKET;
    }
    r->lock = SDL_CreateMutex();
    if (r->lock == NULL) {
        free(r);
        return NULL;
    }
    r->reader = SDL_CreateThread(relayReaderFn, "bothost-relay-in", r);
    r->poller = SDL_CreateThread(relayPollerFn, "bothost-relay-out", r);
    if (r->reader == NULL || r->poller == NULL) {
        /* With no relay the child cannot run. No kill and no join here: a
         * reader that started waits on the child's pipe until the child
         * ended, and the caller's thread must not wait for that. The
         * caller kills the child and stops the relay once the child ended
         * (botHostRelayRunning). A poller that started ends at its next
         * pass. */
        HOST_ERROR("[bothost] the relay's threads did not start");
        r->failed = true;
        SDL_SetAtomicInt(&r->stop, 1);
    }
    return r;
}

bool botHostRelayRunning(const BotHostRelay *r) {
    return r != NULL && !r->failed;
}

unsigned long botHostRelayOverLimit(BotHostRelay *r) {
    return r != NULL ? (unsigned long)SDL_GetAtomicInt(&r->overLimit) : 0ul;
}

void botHostRelayStop(BotHostRelay *r) {
    int i;
    if (r == NULL) return;
    SDL_SetAtomicInt(&r->stop, 1);
    /* The reader ends when the child's end of the pipe closed. */
    if (r->reader != NULL) SDL_WaitThread(r->reader, NULL);
    if (r->poller != NULL) SDL_WaitThread(r->poller, NULL);
    for (i = 0; i < BOT_HOST_RELAY_MAX_SOCKS; i++) {
        if (r->slots[i].state != SLOT_FREE &&
            r->slots[i].sock != BOLO_INVALID_SOCKET) {
            closesocket(r->slots[i].sock);
        }
    }
    if (r->lock != NULL) SDL_DestroyMutex(r->lock);
    free(r);
}

void botHostRelayCounts(BotHostRelay *r, unsigned long *toServer,
                        unsigned long *fromServer, unsigned long *refused) {
    if (toServer != NULL) {
        *toServer = r != NULL ? (unsigned long)SDL_GetAtomicInt(&r->toServer)
                              : 0ul;
    }
    if (fromServer != NULL) {
        *fromServer =
            r != NULL ? (unsigned long)SDL_GetAtomicInt(&r->fromServer) : 0ul;
    }
    if (refused != NULL) {
        *refused = r != NULL ? (unsigned long)SDL_GetAtomicInt(&r->refused)
                             : 0ul;
    }
}
