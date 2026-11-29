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
 *Name:          mDNS Advertiser
 *Filename:      mdns_advertise.c
 *Purpose:
 *  Inline mDNS service advertiser for _winbolo._udp.local.
 *  A host opens an IPv4 multicast socket when it has an IPv4
 *  LAN address and an IPv6 multicast socket when it has an
 *  IPv6 address (both when it has both) at startup, answers
 *  discovery queries on each straight from the server tick
 *  (no thread of its own), then closes them at shutdown.
 *  The answer record set is built by the socket-free
 *  mdnsAdvertiseBuildRecords (defined below), which Pass B's
 *  test drives directly.
 *
 *  This is the only TU that pulls in the all-static-inline
 *  mdns.h, so the build scopes -Wno-unused-function / /wd4505
 *  to it (see src/server/CMakeLists.txt).
 *********************************************************/

#include "mdns_advertise.h"

#ifdef __EMSCRIPTEN__

/* mDNS LAN advertising relies on multicast sockets and getifaddrs, which
 * the Emscripten runtime does not provide. The hooks compile to no-ops so
 * the WASM server build links without pulling in mdns.h at all. */
void transportUdpServerStartMdnsAdvertiser(unsigned short gamePort) { (void)gamePort; }
void transportUdpServerPollMdnsAdvertiser(struct ServerSim *sim) { (void)sim; }
void transportUdpServerStopMdnsAdvertiser(void) {}
void mdnsAdvertiseSetPlatform(const MdnsPlatformAdvertiser *advertiser) { (void)advertiser; }
void mdnsAdvertiseSetMulticastHold(void (*hold)(bool on)) { (void)hold; }

#else /* !__EMSCRIPTEN__ */

#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "platform_net.h"   /* cross-platform sockets */
#include "bolo_addr.h"      /* BoloAddr, boloAddrLocalForRoute */
#ifndef _WIN32
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#endif

#include "global.h"
#include "server_sim.h"
#include "server_sim_lifecycle.h"
#include "game_sim.h"
#include "bases.h"
#include "pillbox.h"
#include "transport_udp.h"  /* transportUdpServerGetLock */
#include "mdns_records.h"   /* MdnsServerInfo + builder (pulls mdns.h) */
#include "netpacks.h"       /* infoPacketPackViewPolicies / ...2 */
#include "../common/wb_log.h"

/* Single advertiser per process (one server instance per process). A socket
 * below 0 is not open; with both below 0 the advertiser is not running and
 * every hook short-circuits on that, so the poll hook is a cheap no-op when
 * the advertiser was never started or failed to open. */
static struct {
  int            sock4;      /* IPv4 mDNS socket, or -1 */
  int            sock6;      /* IPv6 mDNS socket, or -1 */
  unsigned short gamePort;
} s_mdns = { -1, -1, 0 };

/* The addresses sent in the A and AAAA records, each empty when the host
 * has no address of that family, and the index of the interface the IPv6
 * address belongs to (0 when unknown). */
static struct {
  BoloAddr     v4;
  BoloAddr     v6;
  unsigned int v6IfIndex;
} s_addrs;

/* The platform's own advertiser, when it has one (see mdns_advertise.h).
 * platformPending: started, waiting for the first poll to register.
 * platformRunning: registered; updates and stop go to the platform. */
static const MdnsPlatformAdvertiser *s_platform = NULL;
static struct {
  bool     pending;
  bool     running;
  char     ifName[32];        /* interface of the advertised address (the
                                 IPv4 one when there is one), "" when
                                 unknown */
  Uint64   lastCheckMs;       /* last time the TXT pairs were compared */
  char     lastTxt[512];      /* the pairs last sent, key=value joined */
  size_t   lastTxtLen;
} s_plat;

void mdnsAdvertiseSetPlatform(const MdnsPlatformAdvertiser *advertiser) {
  s_platform = advertiser;
}

/* The platform's hold on incoming multicast while the socket is open (see
 * mdns_advertise.h); NULL calls nothing. */
static void (*s_multicastHold)(bool on) = NULL;

void mdnsAdvertiseSetMulticastHold(void (*hold)(bool on)) {
  s_multicastHold = hold;
}

/* Context threaded through mdns_socket_listen to the query callback: the
 * socket to answer on plus a snapshot of current server state. */
typedef struct {
  int                   sock;
  const MdnsServerInfo *info;
} MdnsAnswerCtx;

/*---------------------------------------------------------
 * Local LAN address discovery (single interface, v1).
 * Picks one IPv4 interface that is up and not loopback.
 * Unlike discovery.c, which broadcasts on every up,
 * broadcast-capable interface, it also passes over
 * point-to-point interfaces (utun, ppp, tun, wg, pdp_ip)
 * and takes one of those only when no other interface is
 * up. The Windows branch takes the first up, non-loopback
 * interface. Multi-interface advertising (one socket per
 * usable iface) is a follow-up. ifNameOut gets the
 * interface's name where the system reports one, ""
 * otherwise.
 *---------------------------------------------------------*/
static bool mdnsFindLocalAddr(struct in_addr *out, char *ifNameOut,
                              size_t ifNameCap) {
  if (ifNameCap > 0) {
    ifNameOut[0] = '\0';
  }
#ifdef _WIN32
  SOCKET s;
  INTERFACE_INFO list[20];
  unsigned long bytesReturned;
  bool found = FALSE;

  s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) {
    return FALSE;
  }
  if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, 0, 0, &list, sizeof(list),
               &bytesReturned, 0, 0) != SOCKET_ERROR) {
    int n = (int)(bytesReturned / sizeof(INTERFACE_INFO));
    int i;
    for (i = 0; i < n; i++) {
      long flags = list[i].iiFlags;
      if ((flags & IFF_UP) && !(flags & IFF_LOOPBACK)) {
        struct sockaddr_in *a = (struct sockaddr_in *)&list[i].iiAddress;
        *out = a->sin_addr;
        found = TRUE;
        break;
      }
    }
  }
  closesocket(s);
  return found;
#else
  struct ifaddrs *ifap, *ifa;
  struct ifaddrs *pick = NULL;

  if (getifaddrs(&ifap) != 0) {
    return FALSE;
  }
  /* A point-to-point link is a phone's mobile data (pdp_ip) or a VPN
   * tunnel (utun), neither of which LAN players can reach the host
   * through, and a phone can list its mobile data link ahead of Wi-Fi.
   * Take the first other interface, and a point-to-point one only when
   * there is nothing else. */
  for (ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
    if (ifa->ifa_addr == NULL || ifa->ifa_addr->sa_family != AF_INET) {
      continue;
    }
    if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK)) {
      continue;
    }
    if (!(ifa->ifa_flags & IFF_POINTOPOINT)) {
      pick = ifa;
      break;
    }
    if (pick == NULL) {
      pick = ifa;
    }
  }
  if (pick != NULL) {
    *out = ((struct sockaddr_in *)pick->ifa_addr)->sin_addr;
    if (ifNameCap > 0 && pick->ifa_name != NULL) {
      snprintf(ifNameOut, ifNameCap, "%s", pick->ifa_name);
    }
  }
  freeifaddrs(ifap);
  return pick != NULL;
#endif
}

/*---------------------------------------------------------
 * The IPv6 address sent in the AAAA record. On POSIX
 * systems it is read from getifaddrs: an interface that is
 * up and not loopback. With preferIf (the interface the
 * IPv4 pick used) only that interface is read, and a host
 * with no IPv6 address on it sends no AAAA record. With
 * preferIf NULL (no IPv4 address) an interface that is not
 * point-to-point is taken over one that is. On the
 * interface, a global or unique-local address is taken
 * over its link-local one. A LAN with no router has only link-local
 * addresses, so a link-local address is still taken when
 * it is all there is. Never loopback.
 *
 * Windows takes the address the routing table sends from
 * (boloAddrLocalForRoute), which is never link-local, so a
 * Windows host on a LAN with no router and no IPv4
 * advertises nothing over IPv6. Listing the interfaces
 * there needs GetAdaptersAddresses and the IP Helper
 * library, which this code does not link.
 *
 * ifNameOut gets the interface's name and *ifIndexOut its
 * index where known, "" and 0 otherwise.
 *---------------------------------------------------------*/
static bool mdnsFindLocalAddr6(const char *preferIf, BoloAddr *out,
                               char *ifNameOut, size_t ifNameCap,
                               unsigned int *ifIndexOut) {
  if (ifNameCap > 0) {
    ifNameOut[0] = '\0';
  }
  *ifIndexOut = 0;
  boloAddrClear(out);
#ifdef _WIN32
  (void)preferIf;
  return boloAddrLocalForRoute(AF_INET6, out) != 0;
#else
  struct ifaddrs *ifap, *ifa;
  struct ifaddrs *pick = NULL;
  int pickScore = -1;

  if (getifaddrs(&ifap) != 0) {
    return FALSE;
  }
  for (ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
    BoloAddr cand;
    int score = 0;
    if (ifa->ifa_addr == NULL || ifa->ifa_addr->sa_family != AF_INET6) {
      continue;
    }
    if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK)) {
      continue;
    }
    if (!boloAddrFromSockaddr(ifa->ifa_addr,
                              (socklen_t)sizeof(struct sockaddr_in6), &cand)) {
      continue;
    }
    if (boloAddrIsUnspecified(&cand) || boloAddrIsLoopback(&cand) ||
        boloAddrIsMappedV4(&cand)) {
      continue;
    }
    /* With a preferred interface (the one the A record's address is on)
     * no other interface is taken: an AAAA record naming another interface,
     * such as a peer-to-peer wireless one, would send a browser to an
     * address it cannot reach on this LAN. Such a host sends no AAAA record
     * and is found by its A record. */
    if (preferIf != NULL &&
        (ifa->ifa_name == NULL || strcmp(ifa->ifa_name, preferIf) != 0)) {
      continue;
    }
    if (!(ifa->ifa_flags & IFF_POINTOPOINT)) {
      score += 2;
    }
    if (!boloAddrIsV6LinkLocal(&cand)) {
      score += 1;
    }
    if (score > pickScore) {
      pick = ifa;
      pickScore = score;
      *out = cand;
    }
  }
  if (pick != NULL) {
    if (pick->ifa_name != NULL) {
      if (ifNameCap > 0) {
        snprintf(ifNameOut, ifNameCap, "%s", pick->ifa_name);
      }
      *ifIndexOut = if_nametoindex(pick->ifa_name);
    }
    if (boloAddrIsV6LinkLocal(out)) {
      /* BSD kernels, macOS among them, return a link-local address from
       * getifaddrs with the interface index written into address bytes 2
       * and 3. Those bytes are zero on the wire, so they are cleared, and
       * the index goes in the scope id instead. */
      struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)&out->ss;
      sin6->sin6_addr.s6_addr[2] = 0;
      sin6->sin6_addr.s6_addr[3] = 0;
      if (*ifIndexOut != 0) {
        sin6->sin6_scope_id = *ifIndexOut;
      }
    }
    boloAddrSetPort(out, 0);
  }
  freeifaddrs(ifap);
  return pick != NULL;
#endif
}

/* setsockopt with the argument types each platform's declaration takes. */
static int mdnsSetSockOpt(int sock, int level, int name, const void *value,
                          size_t len) {
#ifdef _WIN32
  return setsockopt((SOCKET)sock, level, name, (const char *)value, (int)len);
#else
  return setsockopt(sock, level, name, value, (socklen_t)len);
#endif
}

/* Opens the IPv6 mDNS socket on [::]:5353 and returns it, or -1.
 *
 * IPV6_V6ONLY is set first: without it a socket on [::]:5353 would also
 * receive the IPv4 queries the IPv4 socket receives, and every IPv4 query
 * would be answered twice.
 *
 * mdns_socket_setup_ipv6 joins ff02::fb on interface 0, which leaves the
 * choice of interface to the system. On POSIX systems the group is then
 * joined again on ifIndex, the interface the advertised address belongs to,
 * and IPV6_MULTICAST_IF is set to it, so queries are heard and multicast
 * answers leave on the interface whose address the AAAA record names. A
 * join refused with EADDRINUSE means the first join already chose that
 * interface. When the system refuses the interface 0 join (a LAN with only
 * link-local addresses can have no IPv6 route for the system to choose
 * by), the library leaves the socket unbound; the socket is then used with
 * the ifIndex join alone, bound and set non-blocking here as the library
 * would have done.
 *
 * Windows: no interface index is known there (the address comes from the
 * routing lookup), so the socket keeps the library's interface 0 join and
 * sends on interface 0. */
static int mdnsOpenSocket6(unsigned int ifIndex) {
  struct sockaddr_in6 saddr;
  int v6only = 1;
  int sock;
  bool setupOk;

  memset(&saddr, 0, sizeof(saddr));
  saddr.sin6_family = AF_INET6;
  saddr.sin6_addr   = in6addr_any;
  saddr.sin6_port   = htons(MDNS_PORT);
#ifdef __APPLE__
  saddr.sin6_len = sizeof(saddr);
#endif

  sock = (int)socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
  if (sock < 0) {
    return -1;
  }
  if (mdnsSetSockOpt(sock, IPPROTO_IPV6, IPV6_V6ONLY, &v6only,
                     sizeof(v6only)) != 0) {
    WB_LOG_DEBUG(WB_LOG_CAT_NET, "mdns: IPV6_V6ONLY was refused");
  }
  setupOk = mdns_socket_setup_ipv6(sock, &saddr) == 0;

#ifdef _WIN32
  (void)ifIndex;
#else
  if (ifIndex != 0) {
    struct ipv6_mreq req;
    memset(&req, 0, sizeof(req));
    req.ipv6mr_multiaddr.s6_addr[0]  = 0xFF;
    req.ipv6mr_multiaddr.s6_addr[1]  = 0x02;
    req.ipv6mr_multiaddr.s6_addr[15] = 0xFB;
    req.ipv6mr_interface = ifIndex;
    if (mdnsSetSockOpt(sock, IPPROTO_IPV6, IPV6_JOIN_GROUP, &req,
                       sizeof(req)) != 0 && errno != EADDRINUSE) {
      WB_LOG_DEBUG(WB_LOG_CAT_NET,
                   "mdns: joining ff02::fb on interface %u failed (errno %d)",
                   ifIndex, errno);
      if (!setupOk) {
        mdns_socket_close(sock);
        return -1;
      }
    }
    if (!setupOk) {
      int flags;
      if (bind(sock, (const struct sockaddr *)&saddr,
               (socklen_t)sizeof(saddr)) != 0) {
        mdns_socket_close(sock);
        return -1;
      }
      flags = fcntl(sock, F_GETFL, 0);
      if (flags < 0 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) != 0) {
        mdns_socket_close(sock);
        return -1;
      }
      setupOk = true;
    }
    if (mdnsSetSockOpt(sock, IPPROTO_IPV6, IPV6_MULTICAST_IF, &ifIndex,
                       sizeof(ifIndex)) != 0) {
      WB_LOG_DEBUG(WB_LOG_CAT_NET,
                   "mdns: IPV6_MULTICAST_IF %u was refused (errno %d)",
                   ifIndex, errno);
    }
  }
#endif

  if (!setupOk) {
    mdns_socket_close(sock);
    return -1;
  }
  return sock;
}

/* The address as text for a log line, "none" when it is empty. */
static const char *mdnsAddrText(const BoloAddr *a, char *buf, size_t cap) {
  if (boloAddrFamily(a) == 0 || !boloAddrFormatHost(a, buf, cap)) {
    snprintf(buf, cap, "%s", "none");
  }
  return buf;
}

/*---------------------------------------------------------
 * Record builder — socket-free, the unit Pass B's test
 * drives directly. Reads only the MdnsServerInfo POD.
 *---------------------------------------------------------*/

/* Host name — the SRV target and the A record name. Carries the trailing
 * dot that is part of the wire name; shared across hosts (the SRV port and
 * A address are what actually disambiguate them). */
static const char kHostName[] = "winbolo.local.";

/* mDNS record TTL in seconds. */
#define MDNS_WINBOLO_TTL 60

size_t mdnsAdvertiseBuildRecords(const MdnsServerInfo *info,
                                 mdns_record_t *records, size_t capacity,
                                 char *txtScratch, size_t txtScratchSize) {
  size_t n = 0;
  size_t cursor = 0;
  const char *instance;
  size_t instanceLen;
  uint8_t ip[4];
  const uint8_t *ip6;
  bool haveV4, haveV6;
  int instWritten;

  if (info == NULL || records == NULL || txtScratch == NULL ||
      capacity < MDNS_WINBOLO_RECORD_COUNT) {
    return 0;
  }

  haveV4 = boloAddrFamily(&info->addr4) == AF_INET &&
           boloAddrV4Bytes(&info->addr4, ip);
  haveV6 = boloAddrFamily(&info->addr6) == AF_INET6;
  ip6 = boloAddrV6Bytes(&info->addr6);
  if (!haveV4) {
    memset(ip, 0, sizeof(ip));
  }

  /* Unique per-host service-instance label, formatted into the front of the
   * caller's scratch (it can't be a static const — two LAN hosts must not
   * collapse into one DNS-SD instance). The address + game port make it
   * unique; '-' separators keep it a single DNS label (dots would split it
   * into sub-labels on the wire). A host with an IPv4 address keeps the
   * IPv4 form, which the iOS browser reads the server address from; a host
   * with only an IPv6 address is named from that address's last 32 bits. */
  if (!haveV4 && haveV6 && ip6 != NULL) {
    instWritten = snprintf(txtScratch, txtScratchSize,
                           "WinBolo-v6-%02x%02x%02x%02x-%u.%s",
                           (unsigned)ip6[12], (unsigned)ip6[13],
                           (unsigned)ip6[14], (unsigned)ip6[15],
                           (unsigned)info->port, MDNS_WINBOLO_SERVICE);
  } else {
    instWritten = snprintf(txtScratch, txtScratchSize,
                           "WinBolo-%u-%u-%u-%u-%u.%s",
                           (unsigned)ip[0], (unsigned)ip[1], (unsigned)ip[2],
                           (unsigned)ip[3], (unsigned)info->port,
                           MDNS_WINBOLO_SERVICE);
  }
  if (instWritten < 0 || (size_t)instWritten >= txtScratchSize) {
    return 0;
  }
  instance    = txtScratch;
  instanceLen = (size_t)instWritten;
  cursor      = (size_t)instWritten + 1; /* keep the NUL after the label */

  /* records[0]: PTR _winbolo._udp.local. -> instance (the shared
   * service-enumeration answer). */
  memset(&records[n], 0, sizeof(records[n]));
  records[n].name.str    = MDNS_WINBOLO_SERVICE;
  records[n].name.length = sizeof(MDNS_WINBOLO_SERVICE) - 1;
  records[n].type        = MDNS_RECORDTYPE_PTR;
  records[n].data.ptr.name.str    = instance;
  records[n].data.ptr.name.length = instanceLen;
  records[n].rclass      = MDNS_CLASS_IN;
  records[n].ttl         = MDNS_WINBOLO_TTL;
  n++;

  /* records[1]: SRV instance -> host:port (the real bound game port). */
  memset(&records[n], 0, sizeof(records[n]));
  records[n].name.str    = instance;
  records[n].name.length = instanceLen;
  records[n].type        = MDNS_RECORDTYPE_SRV;
  records[n].data.srv.priority = 0;
  records[n].data.srv.weight   = 0;
  records[n].data.srv.port     = info->port;
  records[n].data.srv.name.str    = kHostName;
  records[n].data.srv.name.length = sizeof(kHostName) - 1;
  records[n].rclass      = MDNS_CLASS_IN;
  records[n].ttl         = MDNS_WINBOLO_TTL;
  n++;

  /* A host -> server IPv4 LAN address, when the host has one. */
  if (haveV4) {
    memset(&records[n], 0, sizeof(records[n]));
    records[n].name.str    = kHostName;
    records[n].name.length = sizeof(kHostName) - 1;
    records[n].type        = MDNS_RECORDTYPE_A;
    records[n].data.a.addr.sin_family = AF_INET;
    memcpy(&records[n].data.a.addr.sin_addr, ip, sizeof(ip));
    records[n].rclass      = MDNS_CLASS_IN;
    records[n].ttl         = MDNS_WINBOLO_TTL;
    n++;
  }

  /* AAAA host -> server IPv6 address, when the host has one. The record
   * carries the 16 address bytes only; a browser takes a link-local
   * address's scope from the interface the answer arrived on. */
  if (haveV6) {
    memset(&records[n], 0, sizeof(records[n]));
    records[n].name.str    = kHostName;
    records[n].name.length = sizeof(kHostName) - 1;
    records[n].type        = MDNS_RECORDTYPE_AAAA;
    memcpy(&records[n].data.aaaa.addr, &info->addr6.ss,
           sizeof(records[n].data.aaaa.addr));
    records[n].rclass      = MDNS_CLASS_IN;
    records[n].ttl         = MDNS_WINBOLO_TTL;
    n++;
  }

  /* Then one TXT record per key=value pair. Values are formatted
   * into txtScratch; keep them in the order documented in mdns_records.h. */
#define MDNS_TXT_ADD(KEY, FMT, ...)                                            \
  do {                                                                        \
    int written;                                                              \
    if (cursor >= txtScratchSize) {                                          \
      return 0;                                                               \
    }                                                                         \
    written = snprintf(txtScratch + cursor, txtScratchSize - cursor,         \
                       FMT, __VA_ARGS__);                                     \
    if (written < 0 || (size_t)written >= txtScratchSize - cursor) {         \
      return 0;                                                               \
    }                                                                         \
    memset(&records[n], 0, sizeof(records[n]));                              \
    records[n].name.str        = instance;                                  \
    records[n].name.length     = instanceLen;                               \
    records[n].type            = MDNS_RECORDTYPE_TXT;                        \
    records[n].data.txt.key.str    = (KEY);                                  \
    records[n].data.txt.key.length = sizeof(KEY) - 1;                        \
    records[n].data.txt.value.str    = txtScratch + cursor;                  \
    records[n].data.txt.value.length = (size_t)written;                      \
    records[n].rclass          = MDNS_CLASS_IN;                              \
    records[n].ttl             = MDNS_WINBOLO_TTL;                           \
    cursor += (size_t)written + 1; /* keep the NUL between values */         \
    n++;                                                                      \
  } while (0)

  MDNS_TXT_ADD("map",     "%s", info->mapName);
  MDNS_TXT_ADD("ver",     "%u.%u.%u", (unsigned)info->versionMajor,
               (unsigned)info->versionMinor, (unsigned)info->versionRevision);
  MDNS_TXT_ADD("players", "%u", (unsigned)info->numPlayers);
  MDNS_TXT_ADD("bases",   "%u", (unsigned)info->numBases);
  MDNS_TXT_ADD("pills",   "%u", (unsigned)info->numPills);
  MDNS_TXT_ADD("pass",    "%d", info->password ? 1 : 0);
  MDNS_TXT_ADD("mines",   "%d", info->mines ? 1 : 0);
  MDNS_TXT_ADD("game",    "%d", (int)info->game);
  MDNS_TXT_ADD("ai",      "%d", (int)info->ai);
  MDNS_TXT_ADD("lobby",   "%d", info->lobby ? 1 : 0);
  MDNS_TXT_ADD("locked",  "%d", info->locked ? 1 : 0);
  MDNS_TXT_ADD("md5",     "%s", info->mapMd5Hex);
  MDNS_TXT_ADD("newp",    "%d", info->allowNewPlayers ? 1 : 0);
  MDNS_TXT_ADD("spingoff","%d", info->smartPingsOff ? 1 : 0);
  MDNS_TXT_ADD("spec",    "%d", info->allowSpectators ? 1 : 0);
  MDNS_TXT_ADD("nspec",   "%u", (unsigned)info->spectatorCount);
  MDNS_TXT_ADD("ranked",  "%d", info->ranked ? 1 : 0);
  MDNS_TXT_ADD("rnd",     "%d", info->randomMap ? 1 : 0);
  MDNS_TXT_ADD("tlim",    "%d", (int)info->timeLimit);
  MDNS_TXT_ADD("humans",  "%u", (unsigned)info->numHumans);
  MDNS_TXT_ADD("bots",    "%u", (unsigned)info->numBots);
  MDNS_TXT_ADD("max",     "%u", (unsigned)info->maxPlayers);
  MDNS_TXT_ADD("view",    "%02X%02X", (unsigned)info->viewPolicies,
               (unsigned)info->viewPolicies2);

#undef MDNS_TXT_ADD

  return n;
}

size_t mdnsAdvertiseTxtPairs(const MdnsServerInfo *info,
                             char *instanceOut, size_t instanceCap,
                             const char **keys, const char **values,
                             size_t capacity,
                             char *scratch, size_t scratchSize) {
  mdns_record_t records[MDNS_WINBOLO_RECORD_COUNT];
  size_t count, i, pairs = 0;
  size_t suffix = sizeof(MDNS_WINBOLO_SERVICE) - 1;
  size_t labelLen;

  if (instanceOut == NULL || instanceCap == 0 || keys == NULL ||
      values == NULL || capacity < MDNS_WINBOLO_TXT_COUNT) {
    return 0;
  }
  count = mdnsAdvertiseBuildRecords(info, records, MDNS_WINBOLO_RECORD_COUNT,
                                    scratch, scratchSize);
  if (count == 0) {
    return 0;
  }

  /* records[0] is the PTR, whose target is "<label>._winbolo._udp.local.";
   * the label is that name less the dot and the service. */
  if (records[0].data.ptr.name.length < suffix + 1) {
    return 0;
  }
  labelLen = records[0].data.ptr.name.length - suffix - 1;
  if (labelLen + 1 > instanceCap) {
    return 0;
  }
  memcpy(instanceOut, records[0].data.ptr.name.str, labelLen);
  instanceOut[labelLen] = '\0';

  /* The builder leaves a NUL after every value it formats into scratch, so
   * each value is already a C string; the keys are string literals. */
  for (i = 0; i < count; i++) {
    if (records[i].type != MDNS_RECORDTYPE_TXT) {
      continue;
    }
    keys[pairs]   = records[i].data.txt.key.str;
    values[pairs] = records[i].data.txt.value.str;
    pairs++;
  }
  return pairs;
}

/*---------------------------------------------------------
 * Live server state -> info POD. Reads the same getters
 * serverHandleInfoRequest uses, plus the lobby/locked
 * state the broadcast/tracker paths can't report.
 *---------------------------------------------------------*/
static void mdnsFillServerInfo(ServerSim *sim, MdnsServerInfo *out) {
  GameSim *gs = serverSimGetGameSim(sim);
  const char *map = serverSimGetMapName(sim);
  int i;
  BYTE numPlayers = 0, numHumans = 0, numBots = 0;

  memset(out, 0, sizeof(*out));
  out->port  = s_mdns.gamePort;
  out->addr4 = s_addrs.v4;
  out->addr6 = s_addrs.v6;
  if (map != NULL) {
    strncpy(out->mapName, map, sizeof(out->mapName) - 1);
  }
  out->versionMajor    = BOLO_VERSION_MAJOR;
  out->versionMinor    = BOLO_VERSION_MINOR;
  out->versionRevision = BOLO_VERSION_REVISION;

  for (i = 0; i < MAX_TANKS; i++) {
    if (serverSimIsPlayerConnected(sim, (BYTE)i)) {
      numPlayers++;
      if (serverSimIsBot(sim, (BYTE)i)) numBots++;
      else                              numHumans++;
    }
  }
  out->numPlayers = numPlayers;
  out->numHumans  = numHumans;
  out->numBots    = numBots;
  out->maxPlayers = serverSimGetMaxPlayers(sim);
  out->numBases   = basesGetNumNeutral(&gs->bs);
  out->numPills   = pillsGetNumNeutral(&gs->pb);
  out->password   = (serverSimGetPassword(sim)[0] != '\0');
  out->mines      = gs->hiddenMines;
  out->game       = gs->game;
  out->ai         = aiNone; /* AI type not tracked in the new sim */
  out->lobby      = (serverSimGetState(sim) == serverStateLobby);
  out->locked     = transportUdpServerGetLock() || !serverSimIsAcceptingJoins(sim);

  {
    const char *md5Hex = serverSimGetMapMd5Hex(sim);
    if (md5Hex[0] != '\0' && !serverSimIsRandomMapEnabled(sim)) {
      strncpy(out->mapMd5Hex, md5Hex, sizeof(out->mapMd5Hex) - 1);
    }
  }
  out->allowNewPlayers = serverSimIsAcceptingJoins(sim);
  out->smartPingsOff   = serverSimGetSmartPingsOff(sim);
  out->allowSpectators = false;  /* future work */
  out->spectatorCount  = 0;      /* future work */
  out->ranked          = serverSimGetRanked(sim);
  out->randomMap       = serverSimIsRandomMapEnabled(sim);
  out->timeLimit       = serverSimGetGameLength(sim);

  /* The same two bytes buildInfoPacket puts in the INFO packet, from the
   * same getters, so a server reports one set of rules on both paths. */
  out->viewPolicies  = infoPacketPackViewPolicies(
      serverSimGetViewPolicy(sim, viewCategoryPill),
      serverSimGetViewPolicy(sim, viewCategoryBase),
      serverSimGetViewPolicy(sim, viewCategoryAlly),
      serverSimGetClassicMode(sim),
      serverSimGetAlliesInTrees(sim));
  out->viewPolicies2 = infoPacketPackViewPolicies2(
      serverSimGetOverviewWindow(sim),
      serverSimGetLineOfSight(sim),
      serverSimGetPositionalSound(sim));
}

/*---------------------------------------------------------
 * Query callback — answer _winbolo._udp.local discovery
 * questions with the built record set.
 *---------------------------------------------------------*/
static int mdnsQueryCallback(int sock, const struct sockaddr *from, size_t addrlen,
                             mdns_entry_type_t entry, uint16_t query_id, uint16_t rtype,
                             uint16_t rclass, uint32_t ttl, const void *data, size_t size,
                             size_t name_offset, size_t name_length, size_t record_offset,
                             size_t record_length, void *user_data) {
  MdnsAnswerCtx *ctx = (MdnsAnswerCtx *)user_data;
  char namebuf[256];
  size_t ofs = name_offset;
  mdns_string_t name;
  mdns_record_t records[MDNS_WINBOLO_RECORD_COUNT];
  char txtScratch[512];
  uint32_t sendbuf[512]; /* 2 KiB, 32-bit aligned for the mdns send path */
  size_t count;
  bool unicast;

  (void)ttl;
  (void)record_offset;
  (void)record_length;
  (void)name_length;

  /* Only questions; answers/authority/additional records are not ours. */
  if (entry != MDNS_ENTRYTYPE_QUESTION) {
    return 0;
  }

  name = mdns_string_extract(data, size, &ofs, namebuf, sizeof(namebuf));
  if (name.length != (sizeof(MDNS_WINBOLO_SERVICE) - 1) ||
      strncmp(name.str, MDNS_WINBOLO_SERVICE, name.length) != 0) {
    return 0; /* not our service */
  }
  if (rtype != MDNS_RECORDTYPE_PTR && rtype != MDNS_RECORDTYPE_SRV &&
      rtype != MDNS_RECORDTYPE_TXT && rtype != MDNS_RECORDTYPE_ANY) {
    return 0;
  }

  count = mdnsAdvertiseBuildRecords(ctx->info, records, MDNS_WINBOLO_RECORD_COUNT,
                                    txtScratch, sizeof(txtScratch));
  if (count == 0) {
    return 0;
  }

  /* records[0] is the PTR answer; the rest ride along as additionals so a
   * single response satisfies the browser's PTR -> SRV/A/TXT resolution. */
  unicast = (rclass & MDNS_UNICAST_RESPONSE) != 0;
  if (unicast) {
    mdns_query_answer_unicast(sock, from, addrlen, sendbuf, sizeof(sendbuf),
                              query_id, (mdns_record_type_t)rtype,
                              name.str, name.length,
                              records[0], NULL, 0, records + 1, count - 1);
  } else {
    mdns_query_answer_multicast(sock, sendbuf, sizeof(sendbuf),
                                records[0], NULL, 0, records + 1, count - 1);
  }
  return 0;
}

/*---------------------------------------------------------
 * Lifecycle hooks.
 *---------------------------------------------------------*/
/* Hands the platform advertiser the current pairs: start on the first
 * poll, update when they changed since the last check, at most once a
 * second. */
#define MDNS_PLATFORM_CHECK_MS 1000

static void mdnsPlatformPoll(ServerSim *sim) {
  MdnsServerInfo info;
  char instance[96];
  const char *keys[MDNS_WINBOLO_TXT_COUNT];
  const char *values[MDNS_WINBOLO_TXT_COUNT];
  char scratch[512];
  char joined[512];
  size_t count, i, len = 0;
  Uint64 now = SDL_GetTicks();

  if (s_plat.running && now - s_plat.lastCheckMs < MDNS_PLATFORM_CHECK_MS) {
    return;
  }
  s_plat.lastCheckMs = now;

  mdnsFillServerInfo(sim, &info);
  count = mdnsAdvertiseTxtPairs(&info, instance, sizeof(instance),
                                keys, values, MDNS_WINBOLO_TXT_COUNT,
                                scratch, sizeof(scratch));
  if (count == 0) {
    return;
  }
  for (i = 0; i < count; i++) {
    int w = snprintf(joined + len, sizeof(joined) - len, "%s=%s;",
                     keys[i], values[i]);
    if (w < 0 || (size_t)w >= sizeof(joined) - len) {
      break;
    }
    len += (size_t)w;
  }

  if (s_plat.pending) {
    s_plat.pending = false;
    if (!s_platform->start(instance, s_mdns.gamePort, s_plat.ifName,
                           keys, values, count)) {
      WB_LOG_WARN(WB_LOG_CAT_NET,
                  "mdns: the platform advertiser did not start");
      return;
    }
    s_plat.running = true;
  } else if (len != s_plat.lastTxtLen ||
             memcmp(joined, s_plat.lastTxt, len) != 0) {
    s_platform->update(keys, values, count);
  } else {
    return;
  }
  memcpy(s_plat.lastTxt, joined, len);
  s_plat.lastTxtLen = len;
}

void transportUdpServerStartMdnsAdvertiser(unsigned short gamePort) {
  struct in_addr v4;
  char ifName6[sizeof(s_plat.ifName)];
  char text4[BOLO_ADDR_STR_LEN];
  char text6[BOLO_ADDR_STR_LEN];
  bool haveV4, haveV6;

  if (s_mdns.sock4 >= 0 || s_mdns.sock6 >= 0 || s_plat.pending ||
      s_plat.running) {
    return; /* already running */
  }

  s_mdns.gamePort = gamePort;
  memset(&v4, 0, sizeof(v4));
  boloAddrClear(&s_addrs.v4);
  boloAddrClear(&s_addrs.v6);
  s_addrs.v6IfIndex = 0;

  haveV4 = mdnsFindLocalAddr(&v4, s_plat.ifName, sizeof(s_plat.ifName));
  if (haveV4) {
    boloAddrFromV4(v4, 0, &s_addrs.v4);
  }
  haveV6 = mdnsFindLocalAddr6(haveV4 && s_plat.ifName[0] != '\0'
                                  ? s_plat.ifName : NULL,
                              &s_addrs.v6, ifName6, sizeof(ifName6),
                              &s_addrs.v6IfIndex);
  if (!haveV4 && !haveV6) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "mdns: no usable LAN interface; advertiser not started");
    return;
  }
  if (!haveV4) {
    /* The platform advertiser registers on the interface of the address
     * being advertised, which is then the IPv6 one. */
    snprintf(s_plat.ifName, sizeof(s_plat.ifName), "%s", ifName6);
  }
  mdnsAddrText(&s_addrs.v4, text4, sizeof(text4));
  mdnsAddrText(&s_addrs.v6, text6, sizeof(text6));

  if (s_platform != NULL) {
    /* Registered on the first poll, which has the server state the TXT
     * record needs. */
    s_plat.pending = true;
    s_plat.lastTxtLen = 0;
    WB_LOG_INFO(WB_LOG_CAT_NET,
                "mdns: advertising %s on port %u (IPv4 %s, IPv6 %s) through "
                "the platform",
                MDNS_WINBOLO_SERVICE, (unsigned)gamePort, text4, text6);
    return;
  }

  if (haveV4) {
    struct sockaddr_in saddr;
    memset(&saddr, 0, sizeof(saddr));
    saddr.sin_family = AF_INET;
    saddr.sin_addr   = v4;
    saddr.sin_port   = htons(MDNS_PORT);
#ifdef __APPLE__
    saddr.sin_len = sizeof(saddr);
#endif
    s_mdns.sock4 = mdns_socket_open_ipv4(&saddr);
    if (s_mdns.sock4 < 0) {
      WB_LOG_DEBUG(WB_LOG_CAT_NET, "mdns: the IPv4 multicast socket did not open");
    }
  }
  if (haveV6) {
    s_mdns.sock6 = mdnsOpenSocket6(s_addrs.v6IfIndex);
    if (s_mdns.sock6 < 0) {
      WB_LOG_DEBUG(WB_LOG_CAT_NET, "mdns: the IPv6 multicast socket did not open");
    }
  }
  if (s_mdns.sock4 < 0 && s_mdns.sock6 < 0) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "mdns: failed to open multicast socket; advertiser not started");
    s_mdns.gamePort = 0;
    boloAddrClear(&s_addrs.v4);
    boloAddrClear(&s_addrs.v6);
    s_addrs.v6IfIndex = 0;
    return;
  }
  if (s_multicastHold != NULL) {
    s_multicastHold(true);
  }

  WB_LOG_INFO(WB_LOG_CAT_NET,
              "mdns: advertising %s on port %u (IPv4 %s, IPv6 %s; sockets: "
              "IPv4 %s, IPv6 %s)",
              MDNS_WINBOLO_SERVICE, (unsigned)gamePort, text4, text6,
              s_mdns.sock4 >= 0 ? "open" : "none",
              s_mdns.sock6 >= 0 ? "open" : "none");
}

void transportUdpServerPollMdnsAdvertiser(struct ServerSim *sim) {
  uint32_t buffer[512]; /* 2 KiB, 32-bit aligned for the mdns listen path */
  MdnsServerInfo info;
  MdnsAnswerCtx ctx;

  if (s_plat.pending || s_plat.running) {
    mdnsPlatformPoll(sim);
    return;
  }
  if (s_mdns.sock4 < 0 && s_mdns.sock6 < 0) {
    return; /* never started — cheap no-op */
  }

  /* Both sockets are non-blocking (mdns.h sets that when it sets them up),
   * so a socket with nothing queued returns at once and neither delays the
   * other or the server tick. The callback answers on the socket the
   * question arrived on. */
  mdnsFillServerInfo(sim, &info);
  ctx.info = &info;
  if (s_mdns.sock4 >= 0) {
    ctx.sock = s_mdns.sock4;
    mdns_socket_listen(s_mdns.sock4, buffer, sizeof(buffer), mdnsQueryCallback, &ctx);
  }
  if (s_mdns.sock6 >= 0) {
    ctx.sock = s_mdns.sock6;
    mdns_socket_listen(s_mdns.sock6, buffer, sizeof(buffer), mdnsQueryCallback, &ctx);
  }
}

void transportUdpServerStopMdnsAdvertiser(void) {
  if (s_plat.pending || s_plat.running) {
    if (s_plat.running) {
      s_platform->stop();
    }
    memset(&s_plat, 0, sizeof(s_plat));
    s_mdns.gamePort = 0;
    memset(&s_addrs, 0, sizeof(s_addrs));
    return;
  }
  if (s_mdns.sock4 < 0 && s_mdns.sock6 < 0) {
    return; /* never started / already stopped */
  }
  if (s_multicastHold != NULL) {
    s_multicastHold(false);
  }
  if (s_mdns.sock4 >= 0) {
    mdns_socket_close(s_mdns.sock4);
    s_mdns.sock4 = -1;
  }
  if (s_mdns.sock6 >= 0) {
    mdns_socket_close(s_mdns.sock6);
    s_mdns.sock6 = -1;
  }
  s_mdns.gamePort = 0;
  memset(&s_addrs, 0, sizeof(s_addrs));
}

#endif /* __EMSCRIPTEN__ */
