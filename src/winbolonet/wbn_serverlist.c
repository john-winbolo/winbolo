/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          wbn_serverlist
 * Filename:      wbn_serverlist.c
 * Purpose:
 *   Parses the WinBolo.net public game list (GET
 *   /api/v1/games). wbnServerListParse is pure cJSON;
 *   wbnFetchServerList drives the transport via
 *   wbn_api_get_public_cancellable in http.c. The WASM build never links
 *   http.c, so it compiles the parser and wbnServerListFree
 *   only; its page fetches the list (src/wasm/finder_wasm.c).
 *********************************************************/

#include "wbn_serverlist.h"

#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "cJSON.h"
#ifndef __EMSCRIPTEN__
#include "http.h"
#endif
#include "bolo_addr.h"     /* boloAddrParse, boloAddrFormatHost — "address6" */
#include "view_policy.h"   /* the view-policy defaults for absent fields */
#include "server_voice_mode.h"  /* serverVoiceOn — the default for an absent "voice" */
/* Here and not in the header: the header reaches UI translation units, and
 * winbolonet_server.h is kept out of those. */
#include "winbolonet_server.h"  /* WBN_SCENARIO_NAME_LEN, WBN_MODS_MAX */

BOLO_STATIC_ASSERT(WBN_SERVERLIST_NAME_LEN == WBN_SCENARIO_NAME_LEN,
                   wbn_serverlist_name_len_matches_wbn_scenario_name_len);
BOLO_STATIC_ASSERT(WBN_SERVERLIST_MODS_MAX == WBN_MODS_MAX,
                   wbn_serverlist_mods_max_matches_wbn_mods_max);

/* Copy a JSON string item into a fixed buffer, truncating to fit.
 * Non-string / NULL items leave dst as an empty string. */
static void copyStringField(const cJSON *item, char *dst, size_t dstSize) {
    if (cJSON_IsString(item) && item->valuestring != NULL) {
        snprintf(dst, dstSize, "%s", item->valuestring);
    } else {
        dst[0] = '\0';
    }
}

/* Read a JSON boolean field. Accepts true/false and tolerates a
 * numeric 0/1. Missing / other types default to false. */
static bool readBoolField(const cJSON *obj, const char *name) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, name);
    if (cJSON_IsBool(item)) {
        return cJSON_IsTrue(item) ? true : false;
    }
    if (cJSON_IsNumber(item)) {
        return item->valueint != 0;
    }
    return false;
}

/* Read a JSON integer field via valueint. Missing / non-number -> 0. */
static int readIntField(const cJSON *obj, const char *name) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, name);
    if (cJSON_IsNumber(item)) {
        return item->valueint;
    }
    return 0;
}

/* Read a JSON integer field, falling back to `def` when the field is
 * missing or not a number. Used by the view policies, whose "absent"
 * value is not 0 for every category. */
static int readIntFieldDef(const cJSON *obj, const char *name, int def) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, name);
    if (cJSON_IsNumber(item)) {
        return item->valueint;
    }
    return def;
}

/* Read a JSON string field into a fixed buffer. Missing -> "". */
static void readStringField(const cJSON *obj, const char *name,
                            char *dst, size_t dstSize) {
    copyStringField(cJSON_GetObjectItemCaseSensitive(obj, name), dst, dstSize);
}

/* Copy src into dst (dstSize bytes), cut to fit on a UTF-8 character
 * boundary: where the cut lands inside a character, back off over its
 * continuation bytes so the character goes whole. */
static void copyUtf8Cut(char *dst, size_t dstSize, const char *src) {
    size_t len = strlen(src);
    if (len > dstSize - 1) {
        len = dstSize - 1;
        while (len > 0 && ((unsigned char)src[len] & 0xC0) == 0x80) {
            len--;
        }
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/* True when s is NULL, empty, or all whitespace. */
static bool isBlank(const char *s) {
    if (s == NULL) {
        return true;
    }
    for (; *s != '\0'; s++) {
        if (!isspace((unsigned char)*s)) {
            return false;
        }
    }
    return true;
}

/* Reads "address6" into dst. Only a bare IPv6 literal another player can
 * reach is kept: a value that is not a string, is bracketed, does not parse
 * as IPv6, is an IPv4-mapped address, or is link-local, loopback or
 * unspecified is stored as "". The full string is parsed before anything is
 * copied, so a long value is refused rather than cut into a different
 * address. The text kept is the address as boloAddrFormatHost prints it. */
static void readAddress6Field(const cJSON *obj, char *dst, size_t dstSize) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, "address6");
    BoloAddr addr;

    dst[0] = '\0';
    if (!cJSON_IsString(item) || item->valuestring == NULL ||
        item->valuestring[0] == '\0' || item->valuestring[0] == '[') {
        return;
    }
    if (!boloAddrParse(item->valuestring, 0, &addr) ||
        boloAddrFamily(&addr) != AF_INET6 || boloAddrIsMappedV4(&addr) ||
        boloAddrIsLinkLocal(&addr) || boloAddrIsLoopback(&addr) ||
        boloAddrIsUnspecified(&addr)) {
        return;
    }
    if (!boloAddrFormatHost(&addr, dst, dstSize)) {
        dst[0] = '\0';
    }
}

static void parseServerEntry(const cJSON *src, WbnServerListEntry *dst) {
    readStringField(src, "address",  dst->address, sizeof(dst->address));
    readAddress6Field(src, dst->address6, sizeof(dst->address6));
    dst->port = readIntField(src, "port");
    readStringField(src, "server_key", dst->serverKey, sizeof(dst->serverKey));
    readStringField(src, "map",      dst->map,      sizeof(dst->map));
    readStringField(src, "map_md5",  dst->mapMd5,   sizeof(dst->mapMd5));
    readStringField(src, "version",  dst->version,  sizeof(dst->version));
    readStringField(src, "country",  dst->country,  sizeof(dst->country));

    dst->gameType = readIntField(src, "game_type");
    dst->ai       = readIntField(src, "ai");

    /* A tracker row missing these fields is read the way an INFO packet
     * missing them is — meaning B in view_policy.h, not the
     * VIEW_POLICY_STOCK_* set. */
    dst->pillView = readIntFieldDef(src, "pillview", viewPolicyAlways);
    dst->baseView = readIntFieldDef(src, "baseview", viewPolicyOff);
    dst->allyView = readIntFieldDef(src, "allyview", viewPolicyAlways);

    /* Decay seconds mean something only where the matching policy is
     * viewPolicyDecay; a tracker that has not learned the fields yet
     * leaves the server's own default standing. */
    dst->pillViewDecay = readIntFieldDef(src, "pillviewdecay",
                                         VIEW_DECAY_DEFAULT_SECS);
    dst->baseViewDecay = readIntFieldDef(src, "baseviewdecay",
                                         VIEW_DECAY_DEFAULT_SECS);
    dst->allyViewDecay = readIntFieldDef(src, "allyviewdecay",
                                         VIEW_DECAY_DEFAULT_SECS);

    /* A tracker that has not learned this field yet leaves the mode at on,
     * which is what every server did before the field existed. */
    dst->voiceMode = readIntFieldDef(src, "voice", serverVoiceOn);

    /* Same for these two: a tracker that has not learned them leaves the
     * expanded overview window with nothing blocking sight. readIntFieldDef
     * hands back whatever number it finds, so each is clamped here — a row
     * must not carry a mode this build has no name for, the same rule the
     * INFO packet and the LAN record apply to their own copies. */
    dst->overviewWindow = readIntFieldDef(src, "overviewwindow",
                                          overviewWindowExpanded);
    if (dst->overviewWindow < 0 || dst->overviewWindow >= OVERVIEW_WINDOW_COUNT) {
        dst->overviewWindow = overviewWindowExpanded;
    }
    dst->lineOfSight = readIntFieldDef(src, "lineofsight", lineOfSightOff);
    if (dst->lineOfSight < 0 || dst->lineOfSight >= LINE_OF_SIGHT_COUNT) {
        dst->lineOfSight = lineOfSightOff;
    }

    dst->mines           = readBoolField(src, "mines");
    dst->password        = readBoolField(src, "password");
    dst->randomMap       = readBoolField(src, "random_map");
    dst->ranked          = readBoolField(src, "ranked");
    dst->inLobby         = readBoolField(src, "in_lobby");
    dst->hasLobby        = readBoolField(src, "has_lobby");
    dst->allowNewPlayers = readBoolField(src, "allow_new_players");
    dst->autoLock        = readBoolField(src, "auto_lock");
    dst->allowGuests     = readBoolField(src, "allow_guests");
    dst->allowSpectators = readBoolField(src, "allow_spectators");
    dst->classicMode     = readBoolField(src, "classicmode");
    dst->alliesInTrees   = readBoolField(src, "alliesintrees");
    dst->positionalSound = readBoolField(src, "positionalsound");
    /* Absent reads as false, which here means smart pings are allowed —
     * the behaviour of every server that predates the key. */
    dst->smartPingsOff   = readBoolField(src, "smartpingsoff");

    /* Whether the row carried the rules at all. Every reader above hands
     * back a back-compatibility value for an absent key, so presence has
     * to be asked separately. "pillview" stands for the set: a tracker
     * either knows the visibility fields and sends them together, or
     * knows none of them. */
    dst->hasViewInfo = cJSON_IsNumber(
        cJSON_GetObjectItemCaseSensitive(src, "pillview"));
    dst->spectatorCount  = readIntField(src, "spectator_count");

    dst->timeLimit   = readBoolField(src, "time_limit");
    dst->timeMinutes = readIntField(src, "time_minutes");
    dst->freeBases   = readIntField(src, "free_bases");
    dst->freePills   = readIntField(src, "free_pills");
    dst->numBases    = readIntField(src, "num_bases");
    dst->numPills    = readIntField(src, "num_pills");

    dst->numPlayers = readIntField(src, "num_players");
    dst->numHumans  = readIntField(src, "num_humans");
    dst->numBots    = readIntField(src, "num_bots");

    /* players: array of usernames; skip blanks, clamp to MAX_TANKS. */
    dst->numPlayerNames = 0;
    const cJSON *players = cJSON_GetObjectItemCaseSensitive(src, "players");
    if (cJSON_IsArray(players)) {
        const cJSON *name = NULL;
        cJSON_ArrayForEach(name, players) {
            if (dst->numPlayerNames >= MAX_TANKS) {
                break;
            }
            if (!cJSON_IsString(name) || isBlank(name->valuestring)) {
                continue;
            }
            snprintf(dst->players[dst->numPlayerNames], PLAYER_NAME_LEN,
                     "%s", name->valuestring);
            dst->numPlayerNames++;
        }
    }

    /* The scenario that decides the round, its human cap and the mods that
     * run. Each is zero when the key is absent; the entry is calloc'd. */
    const cJSON *scenario = cJSON_GetObjectItemCaseSensitive(src, "scenario");
    if (cJSON_IsString(scenario) && scenario->valuestring != NULL) {
        copyUtf8Cut(dst->scenarioName, sizeof(dst->scenarioName),
                    scenario->valuestring);
    } else {
        dst->scenarioName[0] = '\0';
    }
    dst->scenarioMaxPlayers = readIntField(src, "scenario_max_players");
    if (dst->scenarioMaxPlayers < 0) {
        dst->scenarioMaxPlayers = 0;
    } else if (dst->scenarioMaxPlayers > 255) {
        dst->scenarioMaxPlayers = 255;
    }
    /* mods: array of names, in order. A non-string or empty entry is skipped
     * and does not take a slot; the rest clamp to WBN_SERVERLIST_MODS_MAX. */
    dst->modCount = 0;
    const cJSON *mods = cJSON_GetObjectItemCaseSensitive(src, "mods");
    if (cJSON_IsArray(mods)) {
        const cJSON *mod = NULL;
        cJSON_ArrayForEach(mod, mods) {
            if (dst->modCount >= WBN_SERVERLIST_MODS_MAX) {
                break;
            }
            if (!cJSON_IsString(mod) || mod->valuestring == NULL ||
                mod->valuestring[0] == '\0') {
                continue;
            }
            copyUtf8Cut(dst->modNames[dst->modCount],
                        sizeof(dst->modNames[dst->modCount]), mod->valuestring);
            dst->modCount++;
        }
    }

    /* The host's name and description, cleaned by the same rule the info
     * reply's reader applies, so a tracker row and a pinged row show the
     * same text. Absent, null or not a string reads as none. */
    const cJSON *serverName = cJSON_GetObjectItemCaseSensitive(src, "server_name");
    serverTextSanitize(cJSON_IsString(serverName) ? serverName->valuestring : NULL,
                       dst->serverName, sizeof(dst->serverName),
                       SERVER_NAME_MAX);
    const cJSON *serverDesc =
        cJSON_GetObjectItemCaseSensitive(src, "server_description");
    serverTextSanitize(cJSON_IsString(serverDesc) ? serverDesc->valuestring : NULL,
                       dst->serverDescription, sizeof(dst->serverDescription),
                       SERVER_DESC_MAX);
}

bool wbnServerListParse(const char *json, WbnServerList *out) {
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));

    if (json == NULL) {
        return false;
    }

    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        return false;
    }
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }

    /* "servers" must be present and an array. */
    cJSON *servers = cJSON_GetObjectItemCaseSensitive(root, "servers");
    if (!cJSON_IsArray(servers)) {
        cJSON_Delete(root);
        return false;
    }

    /* tversion: missing -> 0; any value is accepted (forward-compat). */
    out->tversion = readIntField(root, "tversion");

    /* motd: array of strings, capped at WBN_MOTD_LINES. */
    cJSON *motd = cJSON_GetObjectItemCaseSensitive(root, "motd");
    if (cJSON_IsArray(motd)) {
        const cJSON *line = NULL;
        cJSON_ArrayForEach(line, motd) {
            if (out->numMotd >= WBN_MOTD_LINES) {
                break;
            }
            if (!cJSON_IsString(line) || line->valuestring == NULL) {
                continue;
            }
            snprintf(out->motd[out->numMotd], WBN_MOTD_LINE_LEN, "%s",
                     line->valuestring);
            out->numMotd++;
        }
    }

    int n = cJSON_GetArraySize(servers);
    if (n > 0) {
        out->servers = calloc((size_t)n, sizeof(WbnServerListEntry));
        if (out->servers == NULL) {
            cJSON_Delete(root);
            memset(out, 0, sizeof(*out));
            return false;
        }
        out->count = n;
        int i = 0;
        const cJSON *entry = NULL;
        cJSON_ArrayForEach(entry, servers) {
            if (i >= n) {
                break;
            }
            parseServerEntry(entry, &out->servers[i]);
            i++;
        }
    }

    cJSON_Delete(root);
    return true;
}

bool wbnServerListPickAddress(const WbnServerListEntry *e, bool haveV4Route,
                              bool haveV6Route, char *out, size_t outSz) {
    const char *pick = NULL;

    if (out == NULL || outSz == 0) {
        return false;
    }
    out[0] = '\0';
    if (e == NULL) {
        return false;
    }
    if (e->address[0] != '\0' && haveV4Route) {
        pick = e->address;
    } else if (e->address6[0] != '\0' && haveV6Route) {
        pick = e->address6;
    } else if (e->address[0] != '\0') {
        /* No IPv4 route was found, but on an IPv6-only network with NAT64
         * the resolver can still reach a name or an IPv4 address. */
        pick = e->address;
    }
    if (pick == NULL) {
        return false;
    }
    snprintf(out, outSz, "%s", pick);
    return true;
}

#ifndef __EMSCRIPTEN__
bool wbnFetchServerList(WbnServerList *out, volatile int *cancel_flag) {
    char *resp = NULL;
    /* v6=1 asks for "address6" and for the hosts with an IPv6 address only.
     * The web client fetches the list itself (finder_wasm.c) without it,
     * because its sockets are IPv4 only. A fetch the caller gave up on
     * comes back as -2 and is a failed fetch like any other. */
    int code = wbn_api_get_public_cancellable("games?v6=1", &resp,
                                              cancel_flag, NULL);
    if (code < 200 || code >= 300) {
        free(resp);
        if (out != NULL) {
            memset(out, 0, sizeof(*out));
        }
        return false;
    }
    bool ok = wbnServerListParse(resp, out);
    free(resp);
    return ok;
}
#endif

void wbnServerListFree(WbnServerList *out) {
    if (out == NULL) {
        return;
    }
    free(out->servers);
    out->servers = NULL;
    out->count = 0;
}
