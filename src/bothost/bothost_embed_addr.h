/*
 * The server address a player's built-in Bot Host dials: the address the
 * client joined, IPv4 or IPv6, as numeric text the host resolves again.
 *
 * Header only, so the unit tests can drive it without the rest of the
 * built-in host.
 */
#ifndef BOTHOST_EMBED_ADDR_H
#define BOTHOST_EMBED_ADDR_H

#include <stddef.h>

#include "bolo_addr.h" /* BoloAddr, boloAddrFormatHost */

/* Room for any numeric host boloAddrFormatHost writes (an IPv6 address
 * with its %scope included). */
#define BOT_HOST_EMBED_HOST_LEN BOLO_ADDR_STR_LEN

/* Writes the numeric host of addr (no port, no brackets) to out. A mapped
 * IPv4 address is plain dotted IPv4. Returns 1 on success; 0 with out
 * empty when addr is NULL or holds no address. */
static inline int botHostEmbedServerHostText(const BoloAddr *addr, char *out,
                                             size_t outSz) {
    if (out == NULL || outSz == 0) return 0;
    out[0] = '\0';
    if (addr == NULL || addr->len == 0) return 0;
    return boloAddrFormatHost(addr, out, outSz);
}

#endif /* BOTHOST_EMBED_ADDR_H */
