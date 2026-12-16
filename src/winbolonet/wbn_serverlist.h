/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          wbn_serverlist
*Filename:      wbn_serverlist.h
*Purpose:
*  Structs and a pure parser for the WinBolo.net public
*  game list (GET /api/v1/games), plus a thin fetch wrapper
*  that issues the unsigned GET and parses the response.
*********************************************************/

#ifndef __WBN_SERVERLIST_H
#define __WBN_SERVERLIST_H

#include "global.h"   /* MAX_TANKS, PLAYER_NAME_LEN */
#include "server_text.h"   /* SERVER_NAME_LEN / SERVER_DESC_LEN */

#define WBN_MOTD_LINES     8     /* max MOTD lines kept; extras dropped */
#define WBN_MOTD_LINE_LEN  128   /* per-line width incl NUL; longer lines truncated */
#define WBN_SERVERLIST_NAME_LEN 64  /* WBN_SCENARIO_NAME_LEN: a script name, 63 bytes + NUL */
#define WBN_SERVERLIST_MODS_MAX 9   /* WBN_MODS_MAX: the mods one round runs */

typedef struct {
  char address[64];                          /* JSON "address" — the IPv4 address or
                                                a name; "" for a host listed by
                                                its IPv6 address only */
  char address6[64];                         /* JSON "address6" — an IPv6 address
                                                another player can reach; "" when
                                                absent or not usable */
  int  port;                                 /* JSON "port" */
  char serverKey[64];                        /* "server_key" */
  char map[256];                             /* "map" */
  char mapMd5[33];                           /* "map_md5" */
  char version[32];                          /* "version" */
  char country[8];                           /* "country" — may be "" */
  int  gameType;                             /* "game_type" */
  int  ai;                                   /* "ai" (0..3) */
  int  pillView;                             /* "pillview" ViewPolicy; absent = always */
  int  baseView;                             /* "baseview" ViewPolicy; absent = off */
  int  allyView;                             /* "allyview" ViewPolicy; absent = always */
  bool classicMode;                          /* "classicmode"; absent = off */
  bool alliesInTrees;                        /* "alliesintrees"; absent = off */
  int  overviewWindow;                       /* "overviewwindow"; absent = expanded */
  int  lineOfSight;                          /* "lineofsight"; absent = off */
  bool positionalSound;                      /* "positionalsound"; absent = off */
  bool smartPingsOff;                        /* "smartpingsoff"; absent = false,
                                                meaning smart pings ALLOWED */
  /* Whether the row said anything about its visibility rules at all.
   * The fields above always hold something, because an absent key is
   * read as the back-compatibility value; this says whether that is a
   * real answer or a stand-in, so a caller naming the rules can say
   * "not reported" rather than name a set the server never chose. */
  bool hasViewInfo;
  int  pillViewDecay;                        /* "pillviewdecay" secs; absent = 30 */
  int  baseViewDecay;                        /* "baseviewdecay" secs; absent = 30 */
  int  allyViewDecay;                        /* "allyviewdecay" secs; absent = 30 */
  int  voiceMode;                            /* "voice" ServerVoiceMode; absent = on */
  bool mines;                                /* "mines" */
  bool password;                             /* "password" */
  bool randomMap;                            /* "random_map" */
  bool ranked;                               /* "ranked" */
  bool inLobby;                              /* "in_lobby" */
  bool hasLobby;                             /* "has_lobby" */
  bool allowNewPlayers;                      /* "allow_new_players" */
  bool autoLock;                             /* "auto_lock" */
  bool allowGuests;                          /* "allow_guests": logged-out web
                                              * players may join; absent = false.
                                              * WinBolo.net reports false for
                                              * ranked games. */
  bool allowSpectators;                      /* "allow_spectators" (deferred; parsed, default false) */
  int  spectatorCount;                       /* "spectator_count" (deferred; default 0) */
  bool timeLimit;                            /* "time_limit" */
  int  timeMinutes;                          /* "time_minutes" */
  int  freeBases;                            /* "free_bases" */
  int  freePills;                            /* "free_pills" */
  int  numBases;                             /* "num_bases" — total bases */
  int  numPills;                             /* "num_pills" — total pills */
  int  numPlayers;                           /* "num_players" — in-game count incl bots */
  int  numHumans;                            /* "num_humans" */
  int  numBots;                              /* "num_bots" */
  char players[MAX_TANKS][PLAYER_NAME_LEN];  /* "players" usernames, blanks filtered out */
  int  numPlayerNames;                       /* count of real entries in players[] */
  char scenarioName[WBN_SERVERLIST_NAME_LEN];   /* "scenario"; "" when absent */
  int  scenarioMaxPlayers;                      /* "scenario_max_players" 0..255; absent = 0 */
  int  modCount;                                /* length of "mods" as kept */
  char modNames[WBN_SERVERLIST_MODS_MAX][WBN_SERVERLIST_NAME_LEN]; /* "mods", in order */
  char serverName[SERVER_NAME_LEN];          /* "server_name", cleaned; "" when absent */
  char serverDescription[SERVER_DESC_LEN];   /* "server_description", cleaned; "" when absent */
} WbnServerListEntry;

typedef struct {
  int  tversion;
  char motd[WBN_MOTD_LINES][WBN_MOTD_LINE_LEN];
  int  numMotd;
  WbnServerListEntry *servers;   /* heap array, length `count`; NULL when count==0 */
  int  count;
} WbnServerList;

/*********************************************************
*NAME:          wbnServerListParse
*PURPOSE:
* Pure parser for a GET /api/v1/games response body. Zeroes
* *out, then fills it from the JSON. Does no network I/O.
* Returns true on success; on any failure (NULL/non-JSON
* input, a root that is not an object, or an absent/non-array
* "servers") *out is left zeroed and owning nothing, so a
* later wbnServerListFree is a no-op. Unknown fields and a
* tversion other than the expected value are tolerated
* (forward-compatible).
*
*ARGUMENTS:
* json - Response body string (may be NULL)
* out  - Receives the parsed list (caller frees with
*        wbnServerListFree)
*********************************************************/
bool wbnServerListParse(const char *json, WbnServerList *out);

/*********************************************************
*NAME:          wbnServerListPickAddress
*PURPOSE:
* Chooses the address a listed game is pinged and joined at.
* In order: "address" when it is set and this machine has an
* IPv4 route; else "address6" when it is set and this machine
* has an IPv6 route; else "address" when it is set (a name or
* an IPv4 address can still be reached through NAT64 on a
* network with no IPv4 route). Returns true with the chosen
* text in out; returns false with out empty when the row has
* nothing this machine can reach, and the row is then not
* shown. Pure: does no network I/O.
*
*ARGUMENTS:
* e           - The parsed row
* haveV4Route - This machine has an IPv4 route to the Internet
* haveV6Route - This machine has an IPv6 route to the Internet
* out         - Receives the chosen address text
* outSz       - Size of out in bytes
*********************************************************/
bool wbnServerListPickAddress(const WbnServerListEntry *e, bool haveV4Route,
                              bool haveV6Route, char *out, size_t outSz);

/*********************************************************
*NAME:          wbnFetchServerList
*PURPOSE:
* Issues an unsigned GET /api/v1/games?v6=1 via
* wbn_api_get_public_cancellable and parses the response into
* *out. The
* v6=1 query asks WinBolo.net for each row's "address6" and
* for the hosts that have an IPv6 address only; a site that
* does not know the query ignores it. Returns false on any
* non-2xx status (including 429) or a transport error, leaving
* *out zeroed; otherwise returns the parse result. No retry or
* Retry-After handling.
*
* The request can take its whole 30 s when WinBolo.net accepts
* the connection and then sends nothing. A caller that must
* not wait that long sets *cancel_flag to non-zero from
* another thread; the fetch then ends within about a second
* and returns false.
*
*ARGUMENTS:
* out         - Receives the parsed list (caller frees with
*               wbnServerListFree)
* cancel_flag - Polled during the transfer (NULL = no
*               cancellation)
*********************************************************/
bool wbnFetchServerList(WbnServerList *out, volatile int *cancel_flag);

/*********************************************************
*NAME:          wbnServerListFree
*PURPOSE:
* Frees the heap server array held by *out and resets it to
* empty. Safe to call when out is NULL or already zeroed. Does
* not free the fixed-size inline arrays.
*
*ARGUMENTS:
* out - List to free (may be NULL)
*********************************************************/
void wbnServerListFree(WbnServerList *out);

#endif /* __WBN_SERVERLIST_H */
