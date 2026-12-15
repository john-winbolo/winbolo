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
 * Name:          imgui_gamebrowser.cpp
 * Purpose:       ImGui Game Browser dialog.
 *                Table-based server browser with flags,
 *                async pings, and filters.
 *********************************************************/

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <vector>
#include <string>

#include <SDL3/SDL.h>

#include "../../../common/wb_log.h"

#include "imgui.h"
#include "../../imgui_theme.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "imgui_dialog_utils.h"
#include "dialog_prefs_pump.h"
#include "imgui_nav_outline.h"
#include "imgui_controller_prompt.h"
#include "dialog_footer.h"
#include "nanosvg.h"
#include "nanosvgrast.h"
#include "../imgui_steam_nav.h"
#include "../glyphs.h"   /* glyphForActionAuto — controller A/B glyphs */

extern "C" {
#include "../../../steam/steam_input_actions.h"  /* SI_ACTION_MENU_* names */
#include "../sdl3draw.h"
#include "../bg_game.h"
#include "../view3d_switch.h"
#include "../flags.h"
#include "../sdl3imgui.h"
#include "../../ui_mode.h"
#include "../../gamefront.h"
#include "../../../winbolonet/wbn_serverlist.h"
#include "discovery.h"
#include "global.h"
#include "gametype.h"
#include "wire_limits.h"
#include "../../../server/geolookup.h"
#include "../../lang.h"
#include "../input_source.h"
#include "imgui_gamebrowser.h"
#include "imgui_keyboard.h"
#include "../map_preview_view.h"
#include "../map_preview_popup.h"
#include "../../../bolo/public/client_mappreview.h"
#if defined(__ANDROID__)
#include "../../../android/android_device.h"  /* androidDeviceMulticastHold */
#endif

#ifdef __EMSCRIPTEN__
/* The web's internet game list (src/wasm/finder_wasm.c). Start hands the
 * fetch to the page and returns; Take gives 0 until it finishes, then 1 with
 * a malloc'd body the caller frees, or NULL when the fetch failed. Neither
 * waits. Hand-declared, as lobby_internal.h declares the reel's fetch. */
void wasmFinderFetchStart(void);
int  wasmFinderFetchTake(char **out);
/* Record the game a Join or Play as guest picked (main_wasm.c), asGuest for
 * the latter; the finder then closes with openUdpJoin and the page starts
 * that game. */
void wasmFinderJoin(const char *serverKey, bool asGuest);
/* The page's WinBolo.net account (winbolonet_wasm.c), read from
 * /api/v1/me; signing in goes to www.winbolo.net and returns to the finder. */
bool wasmAccountPending(void);
bool wasmAccountSignedIn(void);
void wasmAccountSignInToFinder(void);
/* TRUE, once, when Back or Forward has moved the browser off the finder's
 * history entry (main_wasm.c). */
bool wasmFinderTakeBack(void);
#endif
}

/* The lobby's visibility value renderer and the preset table, so a listed
 * game names its rules in exactly the words and shapes the lobby uses.
 * At file scope, never inside the extern "C" block above: the header
 * pulls in imgui.h, whose templates do not compile with C linkage. */
#include "lobby/lobby_internal.h"

#include "../map_preview_fetch.h"
#include "server_address_parse.h"  /* formatServerAddressHostPort */
#include "bolo_addr.h"             /* BoloAddr, boloAddrLocalForRoute */

static const int DIALOG_W = 1024;
static const int DIALOG_H = 768;

/* Servers older than 1.1.9 are hidden from the tracker list.
 * browserVersionAllowed() (browser_version.h) parses the server's version
 * text into three numbers, in either the old "M.mr" form ("1.19", "2.10")
 * or the "M.m.r" form ("2.1.0"), with any letter suffix ignored, and
 * compares them as numbers. Text it cannot parse is hidden. */
#include "browser_version.h"

/* ---- Per-server enriched data ---- */
struct ServerEntry {
    /* From tracker/broadcast */
    char address[FILENAME_MAX];
    char hostName[256];   /* reverse-DNS name of address; "" until resolved / on PTR miss */
    unsigned short port;
    char mapName[MAP_STR_SIZE];
    char version[FILENAME_MAX];
    BYTE numPlayers;
    int  maxPlayers;     /* server's join-slot cap; 0 when unknown (Internet) */
    BYTE numBases;
    BYTE numPills;
    bool mines;
    gameType game;
    aiType ai;
    bool password;

    /* From info ping response */
    int pingMs;          /* -1 = pending, -2 = timed out */
    WORD freePills;
    WORD freeBases;

    /* Country code for flag (from DNS lookup or mock) */
    char countryCode[3]; /* 2-char ISO + NUL */

    /* Lobby status (derived from inLobby) */
    int lobbyStatus;     /* 1=in lobby, 0=in game (derived from inLobby) */

    /* From WinBolo.net game list (Internet path) */
    char serverKey[64];
    int  numHumans;
    int  numBots;
    bool ranked;
    bool inLobby;
    bool hasLobby;
    bool allowNewPlayers;
    bool autoLock;
    /* The host lets logged-out web players join. WinBolo.net rows only; a
     * LAN row leaves it false. */
    bool allowGuests;
    bool allowSpectators;
    int  spectatorCount;
    bool timeLimit;
    int  timeMinutes;
    bool randomMap;
    char mapMd5[33];
    bool hasRichInfo;    /* false for a legacy 76-byte server that can't report
                          * the flags/counts/md5 fields; gates the rich-only
                          * lines in the detail pane. */
    /* Server visibility rules. An advertisement that doesn't carry them
     * predates them, so it reads as the behaviour of the day: pill
     * always, base off, ally always, classic mode and allies in trees
     * off, the expanded overview window with nothing blocking sight,
     * positional sound off.
     * That back-compatibility reading is not what an unconfigured
     * server runs today - see serverEntryPresetName below. */
    ViewPolicy pillView;
    ViewPolicy baseView;
    ViewPolicy allyView;
    bool classicMode;
    bool alliesInTrees;
    uint8_t overviewWindow;
    uint8_t lineOfSight;
    bool positionalSound;
    /* Whether the game said anything about the eight fields above. They
     * always hold something - an advertisement that stops short of them
     * is read as the back-compatibility set - so this says whether that
     * is the game's answer or a stand-in for one it never gave. */
    bool hasViewInfo;
    /* Voice the server forwards. Unlike the fields above this one has a
     * true answer for a server that says nothing: both wires define an
     * absent value as serverVoiceOn. */
    ServerVoiceMode voiceMode;
    /* Host banned smart pings. Negative sense, so the false a server that
     * says nothing leaves here means they are allowed — what every server
     * did before the setting existed. */
    bool smartPingsOff;
    /* The scripts the round runs. A tracker row fills the name, cap and mods
     * from WinBolo.net and has no description until the server's own reply
     * arrives; a LAN row fills them from that reply. */
    char scenarioName[DISCOVERY_SCRIPT_NAME_LEN];
    char scenarioDescription[DISCOVERY_SCRIPT_DESC_LEN];
    bool hasScriptReply;          /* the server's own reply has filled these */
    int  scenarioMaxPlayers;      /* human cap, 0 = none */
    int  modCount;
    char modNames[DISCOVERY_SCRIPT_MODS_MAX][DISCOVERY_SCRIPT_NAME_LEN];
    /* The host's own short name and description for the server. A tracker
     * row fills them from WinBolo.net, with the description whole; a LAN
     * row, or a tracker row WinBolo.net sent none for, fills them from the
     * server's reply. Empty when the host set none or the server predates
     * them; the row then shows the address as before. Already sanitised by
     * the reader. */
    char serverName[DISCOVERY_SERVER_NAME_LEN];
    char serverDescription[DISCOVERY_SERVER_DESC_LEN];
    std::vector<std::string> players;   /* logged-in usernames, blanks already filtered */
};

/* A tracker row's script names are copied into ServerEntry's discovery-sized
 * buffers, so the two sets of sizes must agree. */
static_assert(DISCOVERY_SCRIPT_NAME_LEN == WBN_SERVERLIST_NAME_LEN,
              "a tracker script name must fit ServerEntry's name buffers");
static_assert(DISCOVERY_SCRIPT_MODS_MAX == WBN_SERVERLIST_MODS_MAX,
              "a tracker row's mods must fit ServerEntry's mod list");
static_assert(DISCOVERY_SERVER_NAME_LEN == SERVER_NAME_LEN &&
              DISCOVERY_SERVER_DESC_LEN == SERVER_DESC_LEN,
              "a tracker row's server name and description must fit whole");

/* Copy the scripts from a server's own reply into e, replacing whatever a
 * tracker row put there. The web build has no LAN search and no info ping,
 * so nothing there asks a server for its own reply. */
#ifndef __EMSCRIPTEN__
static void serverEntrySetScripts(ServerEntry &e, const DiscoveryScripts &sc) {
    int n = sc.modCount;
    if (n > DISCOVERY_SCRIPT_MODS_MAX) n = DISCOVERY_SCRIPT_MODS_MAX;
    SDL_strlcpy(e.scenarioName, sc.scenarioName, sizeof(e.scenarioName));
    SDL_strlcpy(e.scenarioDescription, sc.scenarioDescription,
                sizeof(e.scenarioDescription));
    e.scenarioMaxPlayers = sc.scenarioMaxPlayers;
    e.modCount = n;
    for (int m = 0; m < n; m++) {
        SDL_strlcpy(e.modNames[m], sc.modNames[m], sizeof(e.modNames[m]));
    }
    /* The reply cuts the description to the room left in the packet, and
     * WinBolo.net has it whole, so a tracker row keeps what it was given.
     * Both come from the host's one setting, so they do not disagree. */
    if (e.serverName[0] == '\0' && e.serverDescription[0] == '\0') {
        SDL_strlcpy(e.serverName, sc.serverName, sizeof(e.serverName));
        SDL_strlcpy(e.serverDescription, sc.serverDescription,
                    sizeof(e.serverDescription));
    }
    e.hasScriptReply = true;
}
#endif

/* Compact "Views:" tag for the detail pane. Lists only the categories
 * that differ from the defaults, so a stock server shows nothing at
 * all. Classic mode leads the list because it explains the policies
 * that follow it. Returns "" when the server is stock.
 *
 * The values compared against here are the rules a current unconfigured
 * server runs — the VIEW_POLICY_STOCK_* / OVERVIEW_WINDOW_STOCK /
 * LINE_OF_SIGHT_STOCK set, meaning A in view_policy.h. That is
 * deliberately not the same set as the back-compatibility reading an
 * advertisement missing the rules gets (meaning B; see ServerEntry
 * above). A server old enough to leave them out really does play
 * differently from a stock one, so it gets tagged. */
/* A listed game's advertised rules in the shape the preset table matches.
 * Every field the match needs rides both wires: the tracker row carries
 * pillview / baseview / allyview / classicmode / alliesintrees /
 * overviewwindow / lineofsight / positionalsound, and the INFO packet
 * carries the same eight across its two view bytes. So the browser names a preset exactly the way
 * the lobby does rather than guessing from a subset.
 *
 * Decay seconds are left at zero: a browser row does not carry them, the
 * match ignores them, and no preset uses the Decay policy. A row showing
 * Decay therefore names the policy without the seconds. */
static VisibilitySettings serverEntryVisibility(const ServerEntry &e) {
    VisibilitySettings v;
    memset(&v, 0, sizeof(v));
    v.policy[viewCategoryPill] = (uint8_t)e.pillView;
    v.policy[viewCategoryBase] = (uint8_t)e.baseView;
    v.policy[viewCategoryAlly] = (uint8_t)e.allyView;
    v.classicMode    = e.classicMode;
    v.overviewWindow = e.overviewWindow;
    v.lineOfSight    = e.lineOfSight;
    v.alliesInTrees  = e.alliesInTrees;
    v.positionalSound = e.positionalSound;
    return v;
}

/* The name of the set a listed game is running - the same word the lobby's
 * dropdown shows, from the same table.
 *
 * A game that advertised no rules at all is named Classic rather than run
 * through the match. The back-compatibility set the decoders leave behind
 * for such a game is a statement about bytes, not about play: it matches
 * no preset, so the match would call an old server "Custom", which reads
 * as a host having chosen something. Classic is what an old server
 * actually plays like, and the hover says the rules were not reported. */
static const char *serverEntryPresetName(const ServerEntry &e) {
    VisibilitySettings v;
    if (!e.hasViewInfo) {
        return langGetText(visibilityPresetNameId(visibilityPresetClassic));
    }
    v = serverEntryVisibility(e);
    return langGetText(visibilityPresetNameId(visibilityPresetMatch(&v)));
}

/* Cuts a string down to maxW with an ellipsis, longest prefix that fits.
 * Two lines of every row need it now - the name stops before the ping, and
 * the map name stops before the visibility label - so it is one function
 * rather than the same binary search written twice. A width at or below
 * zero empties the string: there is no room for even the ellipsis. */
static void browserClampText(char *buf, size_t bufSize, float maxW) {
    const char *kEll = "...";
    if (buf == NULL || bufSize == 0) return;
    if (maxW <= 0.0f) { buf[0] = '\0'; return; }
    if (ImGui::CalcTextSize(buf).x <= maxW) return;
    float budget = maxW - ImGui::CalcTextSize(kEll).x;
    if (budget <= 0.0f) { buf[0] = '\0'; return; }
    int lo = 0, hi = (int)SDL_strlen(buf), best = 0;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        char saved = buf[mid]; buf[mid] = '\0';
        float w = ImGui::CalcTextSize(buf).x;
        buf[mid] = saved;
        if (w <= budget) { best = mid; lo = mid + 1; }
        else             { hi = mid - 1; }
    }
    buf[best] = '\0';
    SDL_strlcat(buf, kEll, bufSize);
}

/* What the name of a game's visibility set means, for the hover beside it:
 * the same sentence the lobby's dropdown puts on the entry for that set,
 * then the six settings behind it in words. This and the name replaced a
 * compact "Views: W=.. P=.. B=.. A=.." tag that spelled out only what a
 * server had moved away from stock - the name of the set says more in less
 * room, and it is the word the player will see again in the lobby. */
static std::string visibilityHoverText(const ServerEntry &e) {
    VisibilitySettings v;
    VisibilityPreset   p;
    std::string out;
    char line[192];

    /* Nothing advertised: the heading reads Classic, which is what such a
     * server plays like, so the hover leads with what Classic means and
     * then says why there is nothing behind the name. No list of six
     * values, because the game never gave them. */
    if (!e.hasViewInfo) {
        return std::string(
                   langGetText(visibilityPresetDescId(visibilityPresetClassic)))
               + "\n" + langGetText(STR_DLGBROWSER_VIEWS_UNKNOWN);
    }
    v = serverEntryVisibility(e);
    p = visibilityPresetMatch(&v);

    /* A named set is explained by its own description. A set that is none
     * of them has no description to give, so it is described by what it
     * holds, the way the lobby's Custom row is. */
    if (p != visibilityPresetCustom) {
        out = langGetText(visibilityPresetDescId(p));
    } else {
        lobbyVisibilityDetailsLine(&v, line, sizeof(line));
        out = line;
    }
    /* Then every setting spelled out, in the order the lobby's Details
     * table reads them, so nothing is left to the name alone. */
    for (int c = 0; c < LOBBY_VIS_COLUMN_COUNT; c++) {
        lobbyVisibilityColumnText(&v, c, line, sizeof(line));
        out += "\n";
        out += langGetText(lobbyVisibilityColumnLabelId(c));
        out += ": ";
        out += line;
    }
    return out;
}

static const char *gameTypeStr(gameType g) {
    switch (g) {
    case gameOpen:           return langGetText(STR_DLGGAMEINFO_OPEN);
    case gameTournament:     return langGetText(STR_DLGGAMEINFO_TOURN);
    case gameScripted:       return langGetText(STR_DLGGAMEINFO_SCRIPTED);
    case gameStrictTournament:
    default:                 return langGetText(STR_DLGGAMESETUP_STRICT_SHORT);
    }
}

/* Compact form for the space-constrained list row. */
static const char *gameTypeAbbr(gameType g) {
    switch (g) {
    case gameOpen:           return langGetText(STR_DLGGAMEINFO_OPEN);
    case gameTournament:     return langGetText(STR_DLGBROWSER_TYPE_TOURN_ABBR);
    case gameScripted:       return langGetText(STR_DLGGAMEINFO_SCRIPTED);
    case gameStrictTournament:
    default:                 return langGetText(STR_DLGGAMESETUP_STRICT_SHORT);
    }
}

/* Everything from here to the refresh icon pings servers or searches the LAN,
 * both on threads the web build cannot start (it links without -pthread, so
 * constructing a std::thread throws). The web finder lists internet games
 * only and leaves every row's ping unset. */
#ifndef __EMSCRIPTEN__

/* ---- Async ping worker ---- */
struct PingWork {
    char address[FILENAME_MAX];
    unsigned short port;
    int index;
};

struct PingResult {
    int index;
    int pingMs;       /* >=0 on success, -2 on timeout */
    WORD freePills;
    WORD freeBases;
    WORD numPlayers;
    int  maxPlayers;
    char hostName[256];
    char mapMd5[33];
    bool allowNewPlayers;
    bool inLobby;
    bool allowSpectators;
    BYTE spectatorCount;
    bool ranked;
    bool randomMap;
    BYTE numHumans;
    BYTE numBots;
    int32_t timeLimit;
    bool hasRichInfo;
    ViewPolicy pillView;
    ViewPolicy baseView;
    ViewPolicy allyView;
    bool classicMode;
    bool alliesInTrees;
    uint8_t overviewWindow;
    uint8_t lineOfSight;
    bool positionalSound;
    bool hasViewInfo;
    ServerVoiceMode voiceMode;
    DiscoveryScripts scripts;   /* hasScriptInfo false when the reply carried none */
};

/* Resolve hostname to IP (if needed) and look up country via GeoIP database */
static void resolveCountryCode(ServerEntry &e) {
    e.countryCode[0] = '\0';

    /* Resolve hostname to an IP address string for the geo database */
    char ipStr[FILENAME_MAX];
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(e.address, nullptr, &hints, &res) == 0 && res) {
        if (res->ai_family == AF_INET) {
            struct sockaddr_in *s = (struct sockaddr_in *)res->ai_addr;
            inet_ntop(AF_INET, &s->sin_addr, ipStr, sizeof(ipStr));
        } else if (res->ai_family == AF_INET6) {
            struct sockaddr_in6 *s = (struct sockaddr_in6 *)res->ai_addr;
            inet_ntop(AF_INET6, &s->sin6_addr, ipStr, sizeof(ipStr));
        } else {
            SDL_strlcpy(ipStr, e.address, sizeof(ipStr));
        }
        freeaddrinfo(res);
    } else {
        /* Might already be an IP address string */
        SDL_strlcpy(ipStr, e.address, sizeof(ipStr));
    }

    geoLookupCountry(ipStr, e.countryCode);
}

/* Reverse-resolve a server address (usually a bare IP) to a hostname.
 * Returns true and fills hostOut on success; leaves hostOut untouched on failure
 * (including no PTR record, via NI_NAMEREQD). */
static bool resolveHostName(const char *address, char *hostOut, size_t hostOutSize) {
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(address, nullptr, &hints, &res) != 0 || !res) {
        return false;
    }
    char host[NI_MAXHOST];
    int rc = getnameinfo(res->ai_addr, (socklen_t)res->ai_addrlen,
                         host, sizeof(host), nullptr, 0, NI_NAMEREQD);
    freeaddrinfo(res);
    if (rc != 0) {
        return false;
    }
    SDL_strlcpy(hostOut, host, hostOutSize);
    return true;
}

/* Send an info request to a server and measure RTT.
 * Thin wrapper around discoveryPingServer; the bolo helper owns the
 * socket and the wire-format parsing. */
static PingResult pingServer(const PingWork &work) {
    PingResult res;
    res.index = work.index;
    res.pingMs = -2;
    res.freePills = 0;
    res.freeBases = 0;
    res.numPlayers = 0;
    res.maxPlayers = 0;
    res.hostName[0] = '\0';
    res.mapMd5[0] = '\0';
    res.allowNewPlayers = false;
    res.inLobby = false;
    res.allowSpectators = false;
    res.spectatorCount = 0;
    res.ranked = false;
    res.randomMap = false;
    res.numHumans = 0;
    res.numBots = 0;
    res.timeLimit = 0;
    res.hasRichInfo = false;
    /* What a server that answers with no view rules is read as —
     * meaning B in view_policy.h, deliberately not the
     * VIEW_POLICY_STOCK_* set the tag above compares against. */
    res.pillView = viewPolicyAlways;
    res.baseView = viewPolicyOff;
    res.allyView = viewPolicyAlways;
    res.classicMode = false;
    res.alliesInTrees = false;
    res.overviewWindow = (uint8_t)overviewWindowExpanded;
    res.lineOfSight = (uint8_t)lineOfSightOff;
    res.positionalSound = false;
    res.hasViewInfo = false;
    res.voiceMode = serverVoiceOn;
    memset(&res.scripts, 0, sizeof(res.scripts));

    /* Reverse-DNS the address regardless of whether the UDP info-ping
     * answers, so even unresponsive servers get a hostname. */
    resolveHostName(work.address, res.hostName, sizeof(res.hostName));

    DiscoveryPingResult dpr;
    if (discoveryPingServer(work.address, work.port, &dpr)) {
        res.pingMs    = dpr.rttMs;
        res.freePills = dpr.freePills;
        res.freeBases = dpr.freeBases;
        res.numPlayers = dpr.numPlayers;
        res.maxPlayers = dpr.maxPlayers;
        res.numHumans       = dpr.numHumans;
        res.numBots         = dpr.numBots;
        res.ranked          = dpr.ranked;
        res.inLobby         = dpr.inLobby;
        res.allowNewPlayers = dpr.allowNewPlayers;
        res.allowSpectators = dpr.allowSpectators;
        res.spectatorCount  = dpr.spectatorCount;
        res.randomMap       = dpr.randomMap;
        res.timeLimit       = dpr.timeLimit;
        res.hasRichInfo     = dpr.hasRichInfo;
        res.pillView        = dpr.pillView;
        res.baseView        = dpr.baseView;
        res.allyView        = dpr.allyView;
        res.classicMode     = dpr.classicMode;
        res.alliesInTrees   = dpr.alliesInTrees;
        res.overviewWindow  = dpr.overviewWindow;
        res.lineOfSight     = dpr.lineOfSight;
        res.positionalSound = dpr.positionalSound;
        res.hasViewInfo     = dpr.hasViewInfo;
        res.voiceMode       = dpr.voiceMode;
        res.scripts         = dpr.scripts;
        SDL_strlcpy(res.mapMd5, dpr.mapMd5, sizeof(res.mapMd5));
    }
    return res;
}

/* ---- Bounded ping pool ----
 * The server list can be large; spawning one detached thread per server
 * (and never joining them) let blocking 5s pings pile up across repeated
 * browses. A fixed pool of worker threads drains a queue instead, so at
 * most kPingPoolSize pings run at once regardless of list size. A
 * generation counter — bumped on each new search and on browser open —
 * lets workers drop results that belong to a superseded server list
 * (whose indices no longer match). The pool threads live for the process
 * (like the bot pool) and idle on a condition variable when empty. */
static constexpr int            kPingPoolSize = 8;
struct PingJob { PingWork work; uint64_t gen; };

/* All mutable ping-pool state lives in one heap instance reached via
 * pingPool(). The detached workers outlive normal static destruction, so the
 * cv/mutex/containers must never have their destructors run at process exit. */
struct PingPool {
    std::mutex                  resultsMtx;
    std::vector<PingResult>     results;
    std::mutex                  queueMtx;
    std::condition_variable     queueCv;
    std::deque<PingJob>         queue;
};

static PingPool &pingPool() {
    static PingPool *p = new PingPool();  /* intentionally leaked: detached
        ping workers outlive normal static destruction, so never run these
        destructors — avoids a hang at process exit. */
    return *p;
}

static std::atomic<uint64_t>    s_pingGeneration{0};
static std::once_flag           s_pingPoolOnce;

static void pingWorkerFn() {
    for (;;) {
        PingJob job;
        {
            std::unique_lock<std::mutex> lk(pingPool().queueMtx);
            pingPool().queueCv.wait(lk, [] { return !pingPool().queue.empty(); });
            job = pingPool().queue.front();
            pingPool().queue.pop_front();
        }
        /* Skip work already superseded by a newer search. */
        if (job.gen != s_pingGeneration.load()) continue;
        PingResult pr = pingServer(job.work);
        std::lock_guard<std::mutex> lk(pingPool().resultsMtx);
        if (job.gen == s_pingGeneration.load()) {
            pingPool().results.push_back(pr);
        }
    }
}

static void enqueuePing(const PingWork &w) {
    std::call_once(s_pingPoolOnce, [] {
        for (int i = 0; i < kPingPoolSize; i++) {
            std::thread(pingWorkerFn).detach();
        }
    });
    {
        std::lock_guard<std::mutex> lk(pingPool().queueMtx);
        pingPool().queue.push_back(PingJob{w, s_pingGeneration.load()});
    }
    pingPool().queueCv.notify_one();
}

/* Abandon pending/in-flight pings and clear stale results. Called on each
 * new search and on browser open so old results can't map onto a rebuilt
 * server list. */
static void resetPings() {
    s_pingGeneration.fetch_add(1);
    {
        std::lock_guard<std::mutex> lk(pingPool().queueMtx);
        pingPool().queue.clear();
    }
    std::lock_guard<std::mutex> lk(pingPool().resultsMtx);
    pingPool().results.clear();
}

/* ---- Callback data for async LAN broadcast search ---- */
struct BroadcastCbData {
    std::vector<ServerEntry> *servers;
    std::mutex *serversMtx;
};

static ServerEntry serverEntryFromDiscovery(const DiscoveryServer *src) {
    ServerEntry e = {};
    e.pingMs = -1;
    e.freePills = 0;
    e.freeBases = 0;

    SDL_strlcpy(e.address, src->address, sizeof(e.address));
    e.port = src->port;
    SDL_strlcpy(e.mapName, src->mapName, sizeof(e.mapName));
    SDL_snprintf(e.version, sizeof(e.version), "%u.%u.%u",
                 (unsigned)src->versionMajor, (unsigned)src->versionMinor,
                 (unsigned)src->versionRevision);
    e.numPlayers = src->numPlayers;
    e.maxPlayers = src->maxPlayers;
    e.numBases   = src->numBases;
    e.numPills   = src->numPills;
    e.mines      = src->mines;
    e.game       = src->game;
    e.ai         = src->ai;
    e.password   = src->password;
    e.numHumans       = src->numHumans;
    e.numBots         = src->numBots;
    e.ranked          = src->ranked;
    e.inLobby         = src->inLobby;
    e.allowNewPlayers = src->allowNewPlayers;
    e.allowSpectators = src->allowSpectators;
    e.spectatorCount  = src->spectatorCount;
    e.randomMap       = src->randomMap;
    e.hasRichInfo     = src->hasRichInfo;
    e.pillView        = src->pillView;
    e.baseView        = src->baseView;
    e.allyView        = src->allyView;
    e.classicMode     = src->classicMode;
    e.alliesInTrees   = src->alliesInTrees;
    e.overviewWindow  = src->overviewWindow;
    e.lineOfSight     = src->lineOfSight;
    e.positionalSound = src->positionalSound;
    e.hasViewInfo     = src->hasViewInfo;
    e.voiceMode       = src->voiceMode;
    e.smartPingsOff   = src->smartPingsOff;
    SDL_strlcpy(e.mapMd5, src->mapMd5, sizeof(e.mapMd5));
    /* INFO/TXT time limit is game-length in 50ths-of-a-second ticks; convert
     * to minutes the same way the server does (ticks / (50 * 60)). */
    e.timeLimit   = (src->timeLimit != 0);
    e.timeMinutes = (int)(src->timeLimit / (50 * 60));
    e.lobbyStatus = src->inLobby ? 1 : 0;
    /* A reply with no script bytes (an older server, or an mDNS record)
     * leaves the fields empty for the ping reply to fill. */
    if (src->scripts.hasScriptInfo) {
        serverEntrySetScripts(e, src->scripts);
    }

    resolveCountryCode(e);
    return e;
}

extern "C" void broadcastServerCallback(const DiscoveryServer *server, void *userData) {
    BroadcastCbData *cbd = (BroadcastCbData *)userData;

    ServerEntry e = serverEntryFromDiscovery(server);

    int idx;
    {
        std::lock_guard<std::mutex> lock(*cbd->serversMtx);
        /* Deduplicate: skip if we already have this server (same address+port) */
        for (size_t i = 0; i < cbd->servers->size(); i++) {
            if ((*cbd->servers)[i].port == e.port &&
                strcmp((*cbd->servers)[i].address, e.address) == 0) {
                return;
            }
        }
        idx = (int)cbd->servers->size();
        cbd->servers->push_back(e);
    }

    /* Queue a ping for this server (bounded pool). */
    PingWork pw = {};
    SDL_strlcpy(pw.address, e.address, FILENAME_MAX);
    pw.port = e.port;
    pw.index = idx;
    enqueuePing(pw);
}

#endif /* !__EMSCRIPTEN__ */

/* ---- Refresh icon (loaded from SVG) ---- */
static SDL_Texture *s_refreshIcon = nullptr;
static bool s_refreshIconAttempted = false;

/* ---- Lock icon (loaded from SVG, white so it can be tinted per state) ---- */
static SDL_Texture *s_lockIcon = nullptr;
static bool s_lockIconAttempted = false;

/* ---- Voice icons for the detail pane's voice row (white masks) ----
 * The plain speaker stands for both On and Proximity; there is no
 * distance or falloff art in data/ui/, so the word beside it carries
 * the difference. */
static SDL_Texture *s_voiceIcon = nullptr;
static SDL_Texture *s_voiceMutedIcon = nullptr;
static bool s_voiceIconsAttempted = false;

#ifdef __EMSCRIPTEN__
/* How long the web finder waits on the page's /api/v1/me check before it
 * reads the player as signed out. A fetch that fails never reports back; the
 * account block in imgui_winbolonet.cpp waits the same. */
#define FINDER_ACCOUNT_CHECK_MS 5000

enum FinderAccount {
    FINDER_ACCOUNT_CHECKING,
    FINDER_ACCOUNT_SIGNED_OUT,
    FINDER_ACCOUNT_SIGNED_IN
};

/* The player's account as Join sees it, timed from when the finder opened.
 * A name that arrives after the wait still switches it to signed in. */
static FinderAccount finderAccountState(Uint64 openedMs) {
    if (wasmAccountSignedIn()) {
        return FINDER_ACCOUNT_SIGNED_IN;
    }
    if (wasmAccountPending() &&
        SDL_GetTicks() - openedMs < FINDER_ACCOUNT_CHECK_MS) {
        return FINDER_ACCOUNT_CHECKING;
    }
    return FINDER_ACCOUNT_SIGNED_OUT;
}

/* Whether the web can join this row: it needs the key its /join/ address
 * is built from, and a game the list says is taking new players (the red
 * Locked/Full dot). */
static bool finderRowJoinable(const ServerEntry &e) {
    return e.serverKey[0] != '\0' && e.allowNewPlayers;
}
#endif

extern "C" int imguiGameBrowserShow(const char *title, int useTracker) {
    /* Copy title — the caller passes langGetText() which returns a shared
     * static buffer that gets overwritten by any later langGetText() call
     * (e.g. from the background game's newswire/assistant messages). */
    char titleBuf[256];
    SDL_strlcpy(titleBuf, title ? title : "", sizeof(titleBuf));
    title = titleBuf;

#ifdef __EMSCRIPTEN__
    /* The web finder lists internet games only: there is no LAN search. */
    useTracker = 1;
#endif

    SDL_Window *window = sdl3DrawGetWindow();
    SDL_Renderer *renderer = sdl3DrawGetRenderer();
    if (!window || !renderer) return -1;

    /* Save logical presentation (Android sets one for the game view) */
    int savedLogW = 0, savedLogH = 0;
    SDL_RendererLogicalPresentation savedLogMode = SDL_LOGICAL_PRESENTATION_DISABLED;
    dialogSaveLogicalPresentation(renderer, &savedLogW, &savedLogH, &savedLogMode);

    /* Get screen size and compute UI scale */
    int screenW, screenH;
    SDL_GetWindowSize(window, &screenW, &screenH);
    if (screenW <= 0 || screenH <= 0) { screenW = 1024; screenH = 768; }
    float s = dialogComputeScale(screenW, screenH);

#if !BOLO_MOBILE
    /* On desktop, resize window */
    dialogSetWindowSize(window, DIALOG_W, DIALOG_H);
    {
      MessageArgs args = {};
      SDL_strlcpy(args.string1, title, sizeof(args.string1));
      dialogSetWindowTitle(window, langGetTextFmt(STR_DLGBROWSER_WINTITLE, &args));
    }
    SDL_SetWindowResizable(window, true);
#endif
    dialogRestorePosition(window);
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);

    /* Set up ImGui context for this dialog */
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    imguiRegisterPlatformOpenUrl();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    /* Apply font and touch scaling */
    dialogApplyScaling(s);

    /* Load flag atlas for this dialog's ImGui context */
    flagsCreate(renderer);

    /* Open GeoIP database for country flag lookups. Only a LAN row looks its
     * country up; an internet row takes it from the list, so the web build,
     * which has no LAN search, never opens the database. */
#ifndef __EMSCRIPTEN__
    if (!geoLookupIsLoaded()) {
#if BOLO_MOBILE
        /* Android assets can't be mmap'd.  Extract the mmdb file from
         * the APK asset to a real filesystem path in the cache dir. */
        {
            const char *assetPath = "data/ipinfo_lite.mmdb";
            const char *prefPath = SDL_GetPrefPath("winbolo", "winbolo");
            char cachePath[1024] = {};
            if (prefPath) {
                SDL_snprintf(cachePath, sizeof(cachePath), "%sipinfo_lite.mmdb", prefPath);
                SDL_IOStream *src = SDL_IOFromFile(assetPath, "rb");
                if (src) {
                    Sint64 sz = SDL_GetIOSize(src);
                    if (sz > 0) {
                        void *buf = SDL_malloc((size_t)sz);
                        if (buf && SDL_ReadIO(src, buf, (size_t)sz) == (size_t)sz) {
                            SDL_IOStream *dst = SDL_IOFromFile(cachePath, "wb");
                            if (dst) {
                                SDL_WriteIO(dst, buf, (size_t)sz);
                                SDL_CloseIO(dst);
                            }
                        }
                        SDL_free(buf);
                    }
                    SDL_CloseIO(src);
                }
            }
            if (cachePath[0]) {
                geoLookupCreate(cachePath);
            }
        }
#else
        if (!geoLookupCreate("data/ipinfo_lite.mmdb")) {
            /* Try without data/ prefix */
            geoLookupCreate("ipinfo_lite.mmdb");
        }
#endif
        WB_LOG_INFO(WB_LOG_CAT_ASSET, "[GameBrowser] GeoIP database loaded: %s", geoLookupIsLoaded() ? "yes" : "no");
    }
#endif

    /* Background game */
    BgGame *bg = bgGameGetShared();
    bool hasBg = (bg != nullptr);
    Uint64 lastTickTime = SDL_GetTicks();

    /* Server list — static so background threads can add entries */
    static std::vector<ServerEntry> servers;
    static std::mutex serversMtx;
    int selectedItem = -1;
    char selKeyAddr[FILENAME_MAX] = "";   /* address of the selected server; "" = none */
    unsigned short selKeyPort = 0;        /* its port — together a stable identity across rebuilds */
    {
        std::lock_guard<std::mutex> lock(serversMtx);
        servers.clear();
    }

    /* Search thread state — static so a detached thread can safely finish
     * writing after the dialog function returns (avoids blocking on exit). */
    static std::atomic<bool> searching(false);
    static std::atomic<bool> searchDone(false);
    /* Set by the mDNS worker when its window ends. A search is complete only
     * once both workers are done, so the frame loop never waits on a join:
     * where the broadcast fails at once (iOS without the multicast
     * entitlement) the mDNS worker still has its whole window to run. */
    static std::atomic<bool> mdnsDone(true);
#ifndef __EMSCRIPTEN__
    static std::thread searchThread;
    /* LAN mDNS browse runs on its own thread alongside the broadcast worker
     * (non-tracker searches only); both feed broadcastServerCallback, which
     * dedupes by address+port under serversMtx. */
    static std::thread mdnsThread;
    /* Set to give up on the internet list fetch in flight. Leaving the
     * finder joins searchThread, and the fetch takes its whole 30 s when
     * WinBolo.net accepts the connection and then sends nothing; without
     * this the window stops for that long on Cancel, New Game, Manual or a
     * quit. The fetch polls it about once a second. */
    static volatile int searchCancel = 0;
#endif
    static bool searchResultOk = false;
    static WbnServerList searchResultList = {};
    /* Whether this machine had an IPv4 and an IPv6 route when the list was
     * fetched; wbnServerListPickAddress reads them to choose each row's
     * address. The search thread sets both before searchDone. The web build
     * leaves them as they start: its sockets are IPv4 only. */
    static bool searchHaveV4Route = true;
    static bool searchHaveV6Route = false;

#ifdef __EMSCRIPTEN__
    /* On the web a search is a fetch the page runs. One the last finder left
     * running is forgotten here; the refresh this open starts replaces it on
     * the page, so its reply is never taken. */
    searching = false;
    searchDone = false;
#else
    /* Clean up any leftover state from a previous detached search */
    if (searchDone) {
        searchDone = false;
        searching = false;
        if (searchThread.joinable()) searchThread.join();
        if (!mdnsDone) discoveryAbortMdnsSearch();
        if (mdnsThread.joinable()) mdnsThread.join();
    }

    /* Drop any pings still in flight from a previous browser session. */
    resetPings();
#endif

    /* Filter state */
    int filterGameType = -1; /* -1 = all */
    bool filterLocked = false;
    int filterLobby = -1;    /* -1 = all, 0 = in game, 1 = in lobby */

    /* Status */
    bool loadingGames = false;
    /* "Click Refresh..." prompt is keyboard/mouse-specific; suppress for gamepad. */
    const char *statusText = (inputSourceCurrent() == INPUT_SOURCE_KEYBOARD)
                                 ? (useTracker ? langGetText(STR_DLGBROWSER_TRACKER_INSTRUCTION) : langGetText(STR_DLGBROWSER_LAN_INSTRUCTION))
                                 : "";

    /* Error popup */
    const char *errorMsg = nullptr;
    bool wantNeedNamePopup = false;

    /* Set Name popup */
    char nameEditBuf[PLAYER_NAME_LEN] = {};

    int result = -1;
    bool running = true;
#ifdef __EMSCRIPTEN__
    const Uint64 openedMs = SDL_GetTicks();
#endif

    /* Auto-refresh on open */
    bool autoRefresh = true;
    bool autoRefreshEnabled = true;   /* user toggle (Internet tab); gates the periodic re-poll */
    /* Last good WinBolo.net MOTD lines; kept across a failed refresh. */
    std::vector<std::string> motdLines;
    bool autoPollEnabled = true;   /* Internet path: cleared on any fetch failure, re-armed on manual refresh */
    Uint64 lastFetchTime = 0;      /* SDL_GetTicks() when the last Internet fetch finished; 0 = none yet */
    constexpr Uint64 kInternetAutoRefreshMs = 20000;  /* ~20s; list freshness window is 5min, so faster is pointless */

    /* Map preview for the detail pane. One view for the whole browser
     * session; the loaded map is swapped when the selected md5 changes.
     * NULL view => preview treated as unavailable (all uses guarded). */
    MapPreviewView *previewView = mapPreviewViewCreate();
#ifndef __EMSCRIPTEN__
    char loadedPreviewMd5[33] = "";
    bool loadedPreviewOk = false;
#endif
    /* Compressed bytes of the currently-loaded preview map, retained so a
     * click on the thumbnail can hand them to the zoomable popup without
     * re-fetching. Refreshed whenever loadedPreviewMd5 changes. */
    std::vector<uint8_t> loadedPreviewComp;
    /* True only on frames where the current selection's preview texture is
     * loaded and current, so the footer Enlarge button isn't offered (or
     * activated) for a stale or missing preview. */
    bool previewEnlargeReady = false;

    /* One-shot: seed controller focus onto the server list the first frame it
     * has rows. Cleared once the seed fires; the row loop doesn't run while the
     * (async-populated) list is empty, so the seed naturally defers until then. */
    bool seedListFocus = true;

    while (running) {
        Uint64 frameCapStart = dialogFrameCapBegin();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            /* The 2D/3D switch, as in a game; the background game follows
               the setting it changes. */
            sdl3ImguiView3dSwitchEvent(&ev);
            ImGui_ImplSDL3_ProcessEvent(&ev);
            dialogHandleGamepadCancelEvent(window, &ev);
            if (dialogHandleDevicePresetEvent(window, &ev)) continue;
            dialogHandleWindowMoveResize(window, &ev);
            if (dialogHandleQuitEvent(window, &ev)) {
                gameFrontSetDlgState(openWelcome);
                running = false;
            }
        }

#ifdef __EMSCRIPTEN__
        /* Back or Forward off the finder's history entry closes it as Cancel
         * does; the browser is already on the menu's entry. */
        if (wasmFinderTakeBack()) {
            gameFrontSetDlgState(openWelcome);
            running = false;
        }
        const FinderAccount account = finderAccountState(openedMs);
#endif

#ifdef __EMSCRIPTEN__
        /* Take the page's reply once it lands and parse it here, standing in
         * for the search thread's wbnFetchServerList. A failed fetch parses
         * nothing and reads as a failed search. */
        if (searching && !searchDone) {
            char *body = nullptr;
            if (wasmFinderFetchTake(&body)) {
                searchResultOk = (body != nullptr) &&
                                 wbnServerListParse(body, &searchResultList);
                free(body);
                searchDone = true;
            }
        }
#endif

        /* Check if background search completed: the main worker and, for a
         * LAN search, the mDNS worker too, so neither join below can block
         * the frame. */
        if (searchDone && mdnsDone) {
            searchDone = false;
#ifndef __EMSCRIPTEN__
            if (searchThread.joinable()) {
                searchThread.join();
            }
            if (mdnsThread.joinable()) {
                mdnsThread.join();
            }
#endif
            searching = false;

            if (useTracker) {
                /* Internet mode: map the WinBolo.net game list into our vector */
                if (searchResultOk) {
                    std::vector<ServerEntry> newServers;
                    for (int i = 0; i < searchResultList.count; i++) {
                        const WbnServerListEntry &w = searchResultList.servers[i];
                        ServerEntry e = {};

                        /* The one address the row is pinged, looked up,
                         * de-duplicated, shown and joined by. A row with
                         * nothing this machine can reach is left out. */
                        if (!wbnServerListPickAddress(&w, searchHaveV4Route,
                                                      searchHaveV6Route,
                                                      e.address,
                                                      sizeof(e.address))) {
                            continue;
                        }
                        e.port = (unsigned short)w.port;
                        SDL_strlcpy(e.mapName, w.map, sizeof(e.mapName));
                        SDL_strlcpy(e.version, w.version, sizeof(e.version));
                        e.game = (gameType)w.gameType;
                        e.ai = (aiType)w.ai;
                        e.mines = w.mines;
                        e.password = w.password;
                        e.numPlayers = (BYTE)w.numPlayers;
                        e.freeBases = (WORD)w.freeBases;
                        e.freePills = (WORD)w.freePills;
                        e.numBases = (BYTE)w.numBases;
                        e.numPills = (BYTE)w.numPills;
                        /* Country comes straight from the JSON on this path. */
                        SDL_strlcpy(e.countryCode, w.country, sizeof(e.countryCode));

                        SDL_strlcpy(e.serverKey, w.serverKey, sizeof(e.serverKey));
                        SDL_strlcpy(e.mapMd5, w.mapMd5, sizeof(e.mapMd5));
                        e.numHumans = w.numHumans;
                        e.numBots = w.numBots;
                        e.ranked = w.ranked;
                        e.inLobby = w.inLobby;
                        e.hasLobby = w.hasLobby;
                        e.allowNewPlayers = w.allowNewPlayers;
                        e.autoLock = w.autoLock;
                        e.allowGuests = w.allowGuests;
                        e.allowSpectators = w.allowSpectators;
                        e.spectatorCount = w.spectatorCount;
                        e.timeLimit = w.timeLimit;
                        e.timeMinutes = w.timeMinutes;
                        e.randomMap = w.randomMap;
                        e.hasRichInfo = true;   /* WinBolo.net JSON always carries the rich fields */
                        e.pillView = (ViewPolicy)w.pillView;
                        e.baseView = (ViewPolicy)w.baseView;
                        e.allyView = (ViewPolicy)w.allyView;
                        e.classicMode = w.classicMode;
                        e.alliesInTrees = w.alliesInTrees;
                        e.overviewWindow = (uint8_t)w.overviewWindow;
                        e.lineOfSight = (uint8_t)w.lineOfSight;
                        e.positionalSound = w.positionalSound;
                        e.hasViewInfo = w.hasViewInfo;
                        e.voiceMode = (ServerVoiceMode)w.voiceMode;
                        e.smartPingsOff = w.smartPingsOff;
                        /* The tracker sends no description; that and
                         * hasScriptReply wait for the server's own reply. */
                        SDL_strlcpy(e.scenarioName, w.scenarioName, sizeof(e.scenarioName));
                        e.scenarioMaxPlayers = w.scenarioMaxPlayers;
                        e.modCount = w.modCount;
                        if (e.modCount > DISCOVERY_SCRIPT_MODS_MAX) e.modCount = DISCOVERY_SCRIPT_MODS_MAX;
                        for (int m = 0; m < e.modCount; m++) {
                            SDL_strlcpy(e.modNames[m], w.modNames[m], sizeof(e.modNames[m]));
                        }
                        SDL_strlcpy(e.serverName, w.serverName, sizeof(e.serverName));
                        SDL_strlcpy(e.serverDescription, w.serverDescription,
                                    sizeof(e.serverDescription));

                        e.players.clear();
                        for (int p = 0; p < w.numPlayerNames; p++) {
                            e.players.emplace_back(w.players[p]);
                        }

                        e.pingMs = -1; /* pending — ping still fires below */
                        e.lobbyStatus = w.inLobby ? 1 : 0;

                        /* Hide servers older than 1.1.9. */
                        if (!browserVersionAllowed(e.version)) {
                            continue;
                        }

                        newServers.push_back(std::move(e));
                    }
                    {
                        std::lock_guard<std::mutex> lock(serversMtx);
                        servers = std::move(newServers);
                        selectedItem = -1;
                    }
                    /* Copy the MOTD out before wbnServerListFree below; a later
                     * failed fetch zeroes the whole struct, so this keeps the
                     * last good MOTD alongside the kept server list. */
                    motdLines.clear();
                    for (int m = 0; m < searchResultList.numMotd; m++) {
                        motdLines.emplace_back(searchResultList.motd[m]);
                    }
                    int total = (int)servers.size();
                    if (total > 0) {
                        statusText = langGetText(STR_DLGBROWSER_GAMES_LOADED);
#ifndef __EMSCRIPTEN__
                        /* Queue async pings to each server (bounded pool) */
                        for (int i = 0; i < total; i++) {
                            PingWork pw = {};
                            SDL_strlcpy(pw.address, servers[i].address, FILENAME_MAX);
                            pw.port = servers[i].port;
                            pw.index = i;
                            enqueuePing(pw);
                        }
#endif
                    } else {
                        statusText = langGetText(STR_DLGBROWSER_NO_GAMES);
                    }
                } else {
                    /* Fetch failed (transport error or 429): keep the last good
                     * list shown and stop auto-polling until the user refreshes. */
                    statusText = langGetText(STR_DLGBROWSER_SEARCH_FAILED);
                    autoPollEnabled = false;
                }
                wbnServerListFree(&searchResultList);
                loadingGames = false;
                lastFetchTime = SDL_GetTicks();
            } else {
                /* LAN mode: servers were added incrementally by the callback,
                 * pings already fired per-server. Just update status. */
                int total;
                {
                    std::lock_guard<std::mutex> lock(serversMtx);
                    total = (int)servers.size();
                    selectedItem = -1;
                }

                if (searchResultOk && total > 0) {
                    statusText = langGetText(STR_DLGBROWSER_GAMES_LOADED);
                } else if (searchResultOk) {
                    statusText = langGetText(STR_DLGBROWSER_NO_GAMES);
                } else {
                    statusText = langGetText(STR_DLGBROWSER_SEARCH_FAILED);
                }
                loadingGames = false;
            }
        }

        /* Process incoming ping results */
#ifndef __EMSCRIPTEN__
        {
            std::lock_guard<std::mutex> lock(pingPool().resultsMtx);
            for (auto &pr : pingPool().results) {
                std::lock_guard<std::mutex> slock(serversMtx);
                if (pr.index >= 0 && pr.index < (int)servers.size()) {
                    servers[pr.index].pingMs = pr.pingMs;
                    /* Copy the reverse-DNS name only when it resolved, so a PTR
                     * miss never clobbers a previously shown name/IP. Applies to
                     * both the LAN and Internet paths. */
                    if (pr.hostName[0] != '\0') {
                        SDL_strlcpy(servers[pr.index].hostName, pr.hostName,
                                    sizeof(servers[pr.index].hostName));
                    }
                    /* Internet path: counts come from the WinBolo.net JSON and
                     * must not be overwritten by the latency ping (a server that
                     * doesn't answer the info-ping would zero them). LAN has no
                     * such source, so the ping still fills the counts there. */
                    if (!useTracker) {
                        servers[pr.index].freePills = pr.freePills;
                        servers[pr.index].freeBases = pr.freeBases;
                        if (pr.numPlayers > 0) {
                            servers[pr.index].numPlayers = (BYTE)pr.numPlayers;
                        }
                        servers[pr.index].maxPlayers      = pr.maxPlayers;
                        servers[pr.index].numHumans       = pr.numHumans;
                        servers[pr.index].numBots         = pr.numBots;
                        servers[pr.index].ranked          = pr.ranked;
                        servers[pr.index].inLobby         = pr.inLobby;
                        servers[pr.index].allowNewPlayers = pr.allowNewPlayers;
                        servers[pr.index].allowSpectators = pr.allowSpectators;
                        servers[pr.index].spectatorCount  = pr.spectatorCount;
                        servers[pr.index].randomMap       = pr.randomMap;
                        servers[pr.index].timeLimit       = (pr.timeLimit != 0);
                        servers[pr.index].timeMinutes     = (int)(pr.timeLimit / (50 * 60));
                        servers[pr.index].hasRichInfo     = pr.hasRichInfo;
                        servers[pr.index].pillView        = pr.pillView;
                        servers[pr.index].baseView        = pr.baseView;
                        servers[pr.index].allyView        = pr.allyView;
                        servers[pr.index].classicMode     = pr.classicMode;
                        servers[pr.index].alliesInTrees   = pr.alliesInTrees;
                        servers[pr.index].overviewWindow  = pr.overviewWindow;
                        servers[pr.index].lineOfSight     = pr.lineOfSight;
                        servers[pr.index].positionalSound = pr.positionalSound;
                        servers[pr.index].hasViewInfo     = pr.hasViewInfo;
                        servers[pr.index].voiceMode       = pr.voiceMode;
                        servers[pr.index].lobbyStatus     = pr.inLobby ? 1 : 0;
                        SDL_strlcpy(servers[pr.index].mapMd5, pr.mapMd5, sizeof(servers[pr.index].mapMd5));
                    }
                    /* Outside the block above: the tracker's list carries the
                     * scripts' names but no description, so a reply that brings
                     * script bytes replaces the tracker's names in both modes.
                     * A reply without them leaves the entry as it is. */
                    if (pr.scripts.hasScriptInfo) {
                        serverEntrySetScripts(servers[pr.index], pr.scripts);
                    }
                }
            }
            pingPool().results.clear();
        }
#endif

        /* Tick the background game at fixed rate (unless paused) */
        if (hasBg && !bg->paused) {
            bgGameTickFixed(bg, &lastTickTime);
        } else if (hasBg && bg->paused) {
            lastTickTime = SDL_GetTicks();
        }

        /* Query actual window size each frame */
        int winW, winH;
        SDL_GetWindowSize(window, &winW, &winH);

        /* Render the zoom popup's tiles to its offscreen texture before the
         * ImGui frame, matching the lobby/map-chooser wiring. */
        mapPreviewPopupRenderOffscreen(renderer, winW, winH);

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        dialogResetTextInputArea(window);
        dialogOverrideFramebufferScale(renderer);
        ImGui::NewFrame();
        imguiSteamNavActivateMenuSet();
        imguiSteamNavFeedCurrentContext();
        controllerDialogsRenderMenu();

        /* Transparent full-screen host window */
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2((float)winW, (float)winH));
        ImGui::SetNextWindowBgAlpha(0.0f);
        ImGui::Begin("##GameBrowserBg", nullptr,
                     ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

        /* Main panel — fill most of the screen */
#if BOLO_MOBILE
        float panelW = (float)winW * 0.90f;
        float panelH = (float)winH * 0.90f;
#else
        const float margin = 40.0f;
        float panelW = (float)winW - margin * 2.0f;
        float panelH = (float)winH - margin * 2.0f;
        if (panelW < 700.0f) panelW = 700.0f;
        if (panelH < 500.0f) panelH = 500.0f;
#endif
        if (panelW > (float)winW * 0.95f) panelW = (float)winW * 0.95f;
        if (panelH > (float)winH * 0.95f) panelH = (float)winH * 0.95f;

        ImGui::SetNextWindowPos(ImVec2(((float)winW - panelW) * 0.5f, ((float)winH - panelH) * 0.5f));
        ImGui::SetNextWindowSize(ImVec2(panelW, panelH));
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGui::Begin("##GameBrowser", nullptr,
                     ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar);

        /* ---- Title bar ---- */
        {
            /* Load refresh icon on first use */
            if (!s_refreshIcon && !s_refreshIconAttempted) {
                s_refreshIconAttempted = true;
                int iconSize = (int)(24.0f * s);
                if (iconSize < 16) iconSize = 16;

                /* Try several path candidates */
                const char *candidates[] = {
                    "data/ui/refresh.svg",
                    NULL /* filled in below with basePath variant */
                };
                char basePathBuf[FILENAME_MAX] = {};
                const char *base = SDL_GetBasePath();
                if (base) {
                    SDL_snprintf(basePathBuf, sizeof(basePathBuf), "%sdata/ui/refresh.svg", base);
                    candidates[1] = basePathBuf;
                }
                for (int i = 0; i < 2 && !s_refreshIcon; i++) {
                    if (candidates[i]) {
                        WB_LOG_DEBUG(WB_LOG_CAT_ASSET, "[GameBrowser] Trying refresh icon: %s", candidates[i]);
                        s_refreshIcon = imguiLoadSvgIcon(renderer, candidates[i], iconSize);
                    }
                }
                WB_LOG_DEBUG(WB_LOG_CAT_ASSET, "[GameBrowser] Refresh icon loaded: %s", s_refreshIcon ? "yes" : "no");
            }

            /* Load lock icon on first use (white mask so it can be tinted per state) */
            if (!s_lockIcon && !s_lockIconAttempted) {
                s_lockIconAttempted = true;
                int iconSize = (int)(24.0f * s);
                if (iconSize < 16) iconSize = 16;

                /* Try several path candidates */
                const char *candidates[] = {
                    "data/ui/lock.svg",
                    NULL /* filled in below with basePath variant */
                };
                char basePathBuf[FILENAME_MAX] = {};
                const char *base = SDL_GetBasePath();
                if (base) {
                    SDL_snprintf(basePathBuf, sizeof(basePathBuf), "%sdata/ui/lock.svg", base);
                    candidates[1] = basePathBuf;
                }
                for (int i = 0; i < 2 && !s_lockIcon; i++) {
                    if (candidates[i]) {
                        WB_LOG_DEBUG(WB_LOG_CAT_ASSET, "[GameBrowser] Trying lock icon: %s", candidates[i]);
                        s_lockIcon = imguiLoadSvgIconWhite(renderer, candidates[i], iconSize);
                    }
                }
                WB_LOG_DEBUG(WB_LOG_CAT_ASSET, "[GameBrowser] Lock icon loaded: %s", s_lockIcon ? "yes" : "no");
            }

            /* Load the two voice icons on first use, same candidate-path
             * shape as the lock icon. Either can come back null; the voice
             * row then draws the word on its own. */
            if (!s_voiceIconsAttempted) {
                s_voiceIconsAttempted = true;
                int iconSize = (int)(24.0f * s);
                if (iconSize < 16) iconSize = 16;

                const char *names[2] = { "speaker.svg", "speaker-muted.svg" };
                SDL_Texture **dests[2] = { &s_voiceIcon, &s_voiceMutedIcon };
                const char *base = SDL_GetBasePath();
                for (int n = 0; n < 2; n++) {
                    char relPath[FILENAME_MAX];
                    char basePathBuf[FILENAME_MAX] = {};
                    SDL_snprintf(relPath, sizeof(relPath), "data/ui/%s", names[n]);
                    const char *candidates[2] = { relPath, NULL };
                    if (base) {
                        SDL_snprintf(basePathBuf, sizeof(basePathBuf), "%sdata/ui/%s",
                                     base, names[n]);
                        candidates[1] = basePathBuf;
                    }
                    for (int i = 0; i < 2 && !*dests[n]; i++) {
                        if (candidates[i]) {
                            WB_LOG_DEBUG(WB_LOG_CAT_ASSET, "[GameBrowser] Trying voice icon: %s", candidates[i]);
                            *dests[n] = imguiLoadSvgIconWhite(renderer, candidates[i], iconSize);
                        }
                    }
                }
                WB_LOG_DEBUG(WB_LOG_CAT_ASSET, "[GameBrowser] Voice icons loaded: %s / %s",
                             s_voiceIcon ? "yes" : "no",
                             s_voiceMutedIcon ? "yes" : "no");
            }

            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.9f, 0.75f, 0.3f, 1.0f));
            ImGui::SetWindowFontScale(1.3f);
            ImGui::Text("%s", title);
            ImGui::SetWindowFontScale(1.0f);
            ImGui::PopStyleColor();

            /* Refresh button on the right side of the title bar */
            bool doRefresh = autoRefresh;
            /* Internet tab: re-poll periodically while open, until a fetch fails. */
            if (useTracker && autoRefreshEnabled && autoPollEnabled && !searching && lastFetchTime != 0 &&
                SDL_GetTicks() - lastFetchTime >= kInternetAutoRefreshMs) {
                doRefresh = true;
            }
            if (s_refreshIcon) {
                float iconH = ImGui::GetTextLineHeight() * 1.3f;
                ImVec2 iconSz(iconH, iconH);
                float pad = ImGui::GetStyle().FramePadding.x * 2.0f;
                ImGui::SameLine(panelW - iconH - pad - 16.0f * s);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() - iconH * 0.15f);
                bool wasSearching = searching;
                if (wasSearching) ImGui::BeginDisabled();
                if (ImGui::ImageButton("##refreshBtn", (ImTextureID)s_refreshIcon, iconSz)) {
                    doRefresh = true;
                }
                imguiHandOnHover();
                if (wasSearching) ImGui::EndDisabled();
            } else {
                /* Text fallback when SVG icon is unavailable */
                float btnW = 70.0f * s;
                ImGui::SameLine(panelW - btnW - 16.0f * s);
                bool wasSearching = searching;
                if (wasSearching) ImGui::BeginDisabled();
                if (ImGui::SmallButton(langGetText(STR_DLGBROWSER_REFRESH))) {
                    doRefresh = true;
                }
                imguiHandOnHover();
                if (wasSearching) ImGui::EndDisabled();
            }
            if (doRefresh) {
                autoRefresh = false;
                autoPollEnabled = true;
                statusText = langGetText(STR_DLGBROWSER_SEARCHING);
                loadingGames = true;

                if (!useTracker) {
                    selectedItem = -1;
                    std::lock_guard<std::mutex> lock(serversMtx);
                    servers.clear();
                }

#ifndef __EMSCRIPTEN__
                bool ut = (useTracker != 0);

                if (searchThread.joinable()) {
                    searchThread.join();
                }
                /* An mDNS window still running is cut short rather than
                 * waited out. */
                if (!mdnsDone) discoveryAbortMdnsSearch();
                if (mdnsThread.joinable()) {
                    mdnsThread.join();
                }
                /* Old search fully stopped: supersede any pings from the
                 * previous list so their results can't land on the rebuilt
                 * indices, and drop pending/in-flight work. */
                resetPings();
#endif

                wbnServerListFree(&searchResultList);
                searchResultOk = false;
                searching = true;
#ifndef __EMSCRIPTEN__
                /* Both workers are joined above, so nothing reads this now.
                 * The last leave may have set it. */
                searchCancel = 0;
#endif

#ifdef __EMSCRIPTEN__
                /* The page fetches the list; the frame loop above takes the
                 * reply when it lands. A fetch still running is replaced. */
                wasmFinderFetchStart();
#else
                struct SearchParams { bool tracker; };
                SearchParams sp = {};
                sp.tracker = ut;

                searchThread = std::thread([sp]() {
                    bool ret = false;
                    if (sp.tracker) {
                        /* Asked once per fetch, here off the frame loop:
                         * each asks the routing table and sends nothing. */
                        BoloAddr routeAddr;
                        searchHaveV4Route =
                            boloAddrLocalForRoute(AF_INET, &routeAddr) != 0;
                        searchHaveV6Route =
                            boloAddrLocalForRoute(AF_INET6, &routeAddr) != 0;
                        ret = wbnFetchServerList(&searchResultList,
                                                 &searchCancel);
                    } else {
                        static BroadcastCbData cbd;
                        cbd.servers = &servers;
                        cbd.serversMtx = &serversMtx;
                        ret = discoveryFindBroadcastGamesAsync(broadcastServerCallback, &cbd);
                    }
                    searchResultOk = ret;
                    searchDone = true;
                });

                /* LAN searches also browse via mDNS on a parallel thread,
                 * feeding the same dedup callback. The broadcast worker above
                 * owns the searchDone/searchResultOk signal; this thread just
                 * contributes additional servers. */
                if (!sp.tracker) {
                    mdnsDone = false;
                    mdnsThread = std::thread([]() {
                        static BroadcastCbData mcbd;
                        mcbd.servers = &servers;
                        mcbd.serversMtx = &serversMtx;
#if defined(__ANDROID__)
                        /* The Wi-Fi driver drops multicast unless the app
                         * holds its multicast lock, and holding it costs
                         * battery, so it is held for the browse alone. */
                        androidDeviceMulticastHold(true);
#endif
                        discoveryFindMdnsGamesAsync(broadcastServerCallback, &mcbd);
#if defined(__ANDROID__)
                        androidDeviceMulticastHold(false);
#endif
                        mdnsDone = true;
                    });
                }
#endif
            }

            ImGui::Separator();
            ImGui::Spacing();
        }

        /* ---- WinBolo.net MOTD (Internet path only) ---- */
        /* Server-supplied content, not a localized UI string. Rendered wrapped
         * in the default text colour with trailing spacing; kept across a
         * failed refresh so it doesn't flicker. */
        if (useTracker && !motdLines.empty()) {
            for (const auto &line : motdLines) {
                ImGui::TextWrapped("%s", line.c_str());
            }
            ImGui::Spacing();
        }

        /* The status line's text: the search state and the server count, with
         * the pings still out while there are any. A lambda, so the iOS
         * layout below can measure the line it will draw. */
        auto statusLineText = [&]() -> const char * {
            int total = (int)servers.size();
            int pendingPings = 0;
            /* The web never pings, so its rows stay unpinged rather than
             * pending and the count stays at zero. */
#ifndef __EMSCRIPTEN__
            {
                std::lock_guard<std::mutex> lock(serversMtx);
                for (auto &sv : servers) {
                    if (sv.pingMs == -1) pendingPings++;
                }
            }
#endif
            MessageArgs args = {};
            SDL_strlcpy(args.string1, statusText, sizeof(args.string1));
            args.number = total;
            if (pendingPings > 0) {
                args.number2 = pendingPings;
                return langGetTextFmt(STR_DLGBROWSER_STATUS_PINGING, &args);
            }
            return langGetTextFmt(STR_DLGBROWSER_STATUS, &args);
        };

        /* ---- Server list + detail pane ---- */
        /* Reserve space for: filters row + separator + status + button row */
        float frameH = ImGui::GetFrameHeightWithSpacing();
        float spacingY = ImGui::GetStyle().ItemSpacing.y;
        float bottomH = frameH       /* filters row */
                       + spacingY     /* Spacing */
                       + 2.0f         /* Separator */
                       + spacingY     /* Spacing */
                       + frameH       /* status text */
                       + spacingY     /* Spacing */
                       + frameH       /* button row */
                       + spacingY;    /* bottom padding */
#if BOLO_MOBILE
        /* iOS is too narrow for the desktop's one row of fixed-width buttons,
         * and the status legend can run off the right edge too. Each button
         * is as wide as its label needs, and every button and legend entry
         * that would pass the right edge starts a new row instead. The rows
         * are worked out here, from the buttons this frame shows, so the
         * list leaves room for them; the drawing below follows iosBreak. */
        auto iosBtnW = [&](const char *label) {
            float w = ImGui::CalcTextSize(label).x
                    + ImGui::GetStyle().FramePadding.x * 2.0f;
            return w > 90.0f * s ? w : 90.0f * s;
        };
        enum {
            IOS_BTN_JOIN, IOS_BTN_SPECTATE, IOS_BTN_ENLARGE, IOS_BTN_REJOIN,
            IOS_BTN_NEWGAME, IOS_BTN_NAME, IOS_BTN_MANUAL, IOS_BTN_CANCEL,
            IOS_BTN_COUNT
        };
        const char *iosBtnLabel[IOS_BTN_COUNT] = {
            langGetText(STR_DLGTCP_JOIN), langGetText(STR_DLGBROWSER_SPECTATE),
            langGetText(STR_DLGBROWSER_ENLARGE_BTN), langGetText(STR_DLGTCP_REJOIN),
            langGetText(STR_DLGBROWSER_NEWGAME),
            langGetText(STR_DLGBROWSER_PLAYER_NAME_BTN),
            langGetText(STR_DLGBROWSER_MANUAL), langGetText(STR_CANCEL)
        };
        const bool iosBtnShown[IOS_BTN_COUNT] = {
            true, true, uiShouldUseControllerMode(), true,
            true, true, true, true
        };
        bool iosBreak[IOS_BTN_COUNT] = {};
        const float iosGap = ImGui::GetStyle().ItemSpacing.x;
        const float iosUsableW = panelW - ImGui::GetStyle().WindowPadding.x * 2.0f;
        {
            float x = 0.0f;
            bool first = true;
            for (int b = 0; b < IOS_BTN_CANCEL; b++) {
                if (!iosBtnShown[b]) continue;
                float w = iosBtnW(iosBtnLabel[b]);
                if (!first && x + iosGap + w > iosUsableW) {
                    iosBreak[b] = true;
                    bottomH += frameH;
                    x = w;
                } else {
                    x += (first ? 0.0f : iosGap) + w;
                }
                first = false;
            }
            /* Cancel sits at the right edge of the last row if it fits
             * there, otherwise alone on a row of its own. */
            if (x + iosGap + iosBtnW(iosBtnLabel[IOS_BTN_CANCEL]) > iosUsableW) {
                iosBreak[IOS_BTN_CANCEL] = true;
                bottomH += frameH;
            }
        }
        /* The same for the legend after the status text: four entries, each
         * a dot and its label. */
        enum { IOS_LEG_LOBBY, IOS_LEG_INGAME, IOS_LEG_LOCKED, IOS_LEG_NORESP, IOS_LEG_COUNT };
        const langid iosLegLabel[IOS_LEG_COUNT] = {
            STR_DLGBROWSER_ST_LOBBY, STR_DLGBROWSER_ST_INGAME,
            STR_DLGBROWSER_ST_LOCKED, STR_DLGBROWSER_ST_NORESP
        };
        bool iosLegBreak[IOS_LEG_COUNT] = {};
        {
            const float lh = ImGui::GetTextLineHeight();
            const float legGap = 16.0f * s;
            float x = ImGui::CalcTextSize(statusLineText()).x;
            for (int l = 0; l < IOS_LEG_COUNT; l++) {
                float w = lh * 0.60f + 4.0f + 4.0f +
                          ImGui::CalcTextSize(langGetText(iosLegLabel[l])).x;
                if (x + legGap + w > iosUsableW) {
                    iosLegBreak[l] = true;
                    bottomH += frameH;
                    x = w;
                } else {
                    x += legGap + w;
                }
            }
        }
        /* Before every button but the first: beside the last one, or at the
         * start of a new row. */
        auto iosPlace = [&](int b) {
            if (!iosBreak[b]) ImGui::SameLine();
        };
        auto iosLegPlace = [&](int l) {
            if (!iosLegBreak[l]) ImGui::SameLine(0.0f, 16.0f * s);
        };
#endif

        /* Status-dot colours, shared by the legend and the list rows. */
        const ImVec4 dotGreen (0.40f, 0.80f, 0.40f, 1.0f);  /* in lobby */
        const ImVec4 dotOrange(1.00f, 0.60f, 0.20f, 1.0f);  /* in game, accepting */
        const ImVec4 dotRed   (1.00f, 0.40f, 0.40f, 1.0f);  /* locked or full */
        const ImVec4 dotGrey  (0.60f, 0.60f, 0.60f, 1.0f);  /* no response */
        auto dotColorFor = [&](const ServerEntry &se, ImVec4 &colOut, bool &filledOut) {
            if (se.pingMs == -2) { colOut = dotGrey; filledOut = false; return; }
            filledOut = true;
            if (!se.allowNewPlayers ||
                (se.maxPlayers > 0 && (int)se.numPlayers >= se.maxPlayers)) {
                colOut = dotRed;
            } else if (se.inLobby) {
                colOut = dotGreen;
            } else {
                colOut = dotOrange;
            }
        };

        float listH = ImGui::GetContentRegionAvail().y - bottomH;
        if (listH < 120.0f) listH = 120.0f;

        float availW = ImGui::GetContentRegionAvail().x;
        float leftW = availW * 0.42f;
        if (leftW < 240.0f * s) leftW = 240.0f * s;

        /* ---- Left: compact server list ---- */
        ImGui::BeginChild("##ServerListPane", ImVec2(leftW, listH),
                          ImGuiChildFlags_Borders);
        {
            std::lock_guard<std::mutex> lock(serversMtx);

            /* Re-attach the selection to its server by identity, so a list
             * rebuild (refresh / auto-poll / async LAN repopulation) keeps the
             * same row highlighted. -1 when the server is no longer present. */
            if (selKeyAddr[0] != '\0') {
                selectedItem = -1;
                for (int si = 0; si < (int)servers.size(); si++) {
                    if (servers[si].port == selKeyPort &&
                        strcmp(servers[si].address, selKeyAddr) == 0) {
                        selectedItem = si;
                        break;
                    }
                }
            }

            /* Visible set: apply the three filters, then sort alphabetically
             * (case-insensitive) by the displayed name — the reverse-DNS host
             * name once resolved, else the tracker address — with port as the
             * tiebreak. A name key keeps the order steady across the ~20s
             * auto-refresh and as async pings land; only a server's one-time
             * DNS resolution can shift its row. The underlying servers vector
             * keeps its arrival order so async ping results still land on the
             * right index. */
            std::vector<int> visible;
            visible.reserve(servers.size());
            for (int i = 0; i < (int)servers.size(); i++) {
                const ServerEntry &fe = servers[i];
                if (filterGameType >= 0 && (int)fe.game != filterGameType) continue;
                if (filterLocked && fe.password) continue;
                if (filterLobby >= 0 && fe.lobbyStatus != filterLobby) continue;
                visible.push_back(i);
            }
            auto nameKey = [&](int idx) -> const char * {
                const ServerEntry &e = servers[idx];
                if (e.serverName[0] != '\0') return e.serverName;
                return e.hostName[0] != '\0' ? e.hostName : e.address;
            };
            std::stable_sort(visible.begin(), visible.end(),
                             [&](int a, int b) {
                                 int c = SDL_strcasecmp(nameKey(a), nameKey(b));
                                 if (c != 0) return c < 0;
                                 return servers[a].port < servers[b].port;
                             });

            /* Row to seed controller focus onto: the selected server if it is
             * visible, otherwise the first visible row. */
            int seedTarget = -1;
            if (!visible.empty()) {
                seedTarget = visible.front();
                if (selectedItem >= 0) {
                    for (int vi : visible) {
                        if (vi == selectedItem) { seedTarget = selectedItem; break; }
                    }
                }
            }

            for (int vi : visible) {
                int i = vi;
                const ServerEntry &e = servers[i];

                ImGui::PushID(i);

                float pad   = 6.0f * s;
                float lineH = ImGui::GetTextLineHeight();
                float rowH  = lineH * 2.0f + pad * 2.0f;
                float rowW  = ImGui::GetContentRegionAvail().x;

                ImVec2 p0 = ImGui::GetCursorScreenPos();
                bool isSelected = (selectedItem == i);
                ImGui::SetNextItemAllowOverlap();
                if (seedListFocus && i == seedTarget && uiShouldUseControllerMode()) {
                    ImGui::SetKeyboardFocusHere();
                    seedListFocus = false;
                }
                if (ImGui::Selectable("##srv", isSelected,
                                      ImGuiSelectableFlags_AllowDoubleClick,
                                      ImVec2(rowW, rowH))) {
                    /* Join on a mouse double-click, or — in controller mode,
                     * where the row activates via keyboard Space and never a
                     * mouse double-click — on a second A press on the row that
                     * was already selected entering this frame (isSelected is
                     * captured before the assignment below). */
                    bool joinActivate = ImGui::IsMouseDoubleClicked(0) ||
                                        (uiShouldUseControllerMode() && isSelected);
                    selectedItem = i;
                    SDL_strlcpy(selKeyAddr, e.address, sizeof(selKeyAddr));
                    selKeyPort = e.port;
#ifdef __EMSCRIPTEN__
                    /* The web joins as its Join button does, signed in only;
                     * signed out or still checking, the row is only
                     * selected. */
                    if (joinActivate && account == FINDER_ACCOUNT_SIGNED_IN &&
                        finderRowJoinable(e)) {
                        wasmFinderJoin(e.serverKey, false);
                        result = (int)openUdpJoin;
                        running = false;
                    }
#else
                    if (joinActivate) {
                        char playerName[PLAYER_NAME_LEN];
                        gameFrontGetPlayerName(playerName);
                        if (strlen(playerName) == 0) {
                            errorMsg = langGetText(STR_DLGBROWSER_ERR_NEEDNAME);
                            wantNeedNamePopup = true;
                        } else {
                            gameFrontSetUdpOptions(playerName, (char *)e.address, e.port, 0);
                            gameFrontSetAIType(e.ai);
                            gameFrontSetDlgState(openUdpJoin);
                            result = (int)openUdpJoin;
                            running = false;
                        }
                    }
#endif
                }
                imguiHandOnHover();
                ImVec2 pEnd = ImGui::GetCursorScreenPos();

                ImDrawList *dl = ImGui::GetWindowDrawList();
                float contentX  = p0.x + pad;
                float dotW      = 16.0f * s;
                float flagW     = 26.0f * s;
                float textX     = contentX + dotW + flagW;
                float textRight = p0.x + rowW - pad;

                /* Status dot */
                {
                    ImVec4 dcol; bool dfilled;
                    dotColorFor(e, dcol, dfilled);
                    float r = 5.0f * s;
                    ImVec2 c(contentX + r, p0.y + pad + lineH * 0.5f);
                    if (dfilled) dl->AddCircleFilled(c, r, ImGui::GetColorU32(dcol));
                    else         dl->AddCircle(c, r, ImGui::GetColorU32(dcol), 0, 1.5f);
                }

                /* Country flag (overlay item) or a 2-letter fallback */
                bool flagDrawn = false;
                if (e.countryCode[0] != '\0' && e.countryCode[0] != 'X') {
                    ImGui::SetCursorScreenPos(ImVec2(contentX + dotW, p0.y + pad));
                    flagDrawn = drawCountryFlagWithTip(e.countryCode);
                }
                if (!flagDrawn && e.countryCode[0] != '\0') {
                    char cc[3] = { e.countryCode[0], e.countryCode[1], '\0' };
                    dl->AddText(ImVec2(contentX + dotW, p0.y + pad),
                                ImGui::GetColorU32(ImGuiCol_TextDisabled), cc);
                }

                /* Ping string + colour FIRST, so the name can be clamped to
                 * stop before it (a long reverse-DNS otherwise runs under the
                 * right-aligned ping). The web has no ping, so there the
                 * name runs to the row's right edge. */
#ifdef __EMSCRIPTEN__
                float pingLeft = textRight;
#else
                char pingStr[24];
                ImVec4 pcol;
                if (e.pingMs >= 0) {
                    SDL_snprintf(pingStr, sizeof(pingStr), "%dms", e.pingMs);
                    if (e.pingMs < 50)       pcol = ImVec4(0.2f, 1.0f, 0.2f, 1.0f);
                    else if (e.pingMs < 150) pcol = ImVec4(1.0f, 1.0f, 0.2f, 1.0f);
                    else                     pcol = ImVec4(1.0f, 0.3f, 0.3f, 1.0f);
                } else {
                    SDL_snprintf(pingStr, sizeof(pingStr), "%s",
                                 e.pingMs == -1 ? "..." : "--");
                    pcol = ImGui::GetStyle().Colors[ImGuiCol_TextDisabled];
                }
                float pingLeft = textRight - ImGui::CalcTextSize(pingStr).x;
#endif

                /* Name line — the host's server name if it set one, else
                 * the host name if known, else address:port. Clamp its
                 * width to (pingLeft − gap) so a long reverse-DNS can't overlap
                 * the ping; binary-search the longest prefix that fits + "...". */
                char where[288];
                if (e.hostName[0] != '\0') {
                    SDL_snprintf(where, sizeof(where), "%s", e.hostName);
                } else {
                    formatServerAddressHostPort(e.address, e.port, where,
                                                sizeof(where));
                }
                char name[288];
                SDL_snprintf(name, sizeof(name), "%s",
                             e.serverName[0] != '\0' ? e.serverName : where);
                browserClampText(name, sizeof(name),
                                 pingLeft - (8.0f * s) - textX);
                dl->AddText(ImVec2(textX, p0.y + pad),
                            ImGui::GetColorU32(ImGuiCol_Text), name);
                /* A named server hides its address on the row, so pointing
                 * at the name shows the address and the description. Asked
                 * of the name's own rectangle for the same reason as the
                 * visibility label below. */
                if (e.serverName[0] != '\0' || e.serverDescription[0] != '\0') {
                    ImVec2 nMin(textX, p0.y + pad);
                    ImVec2 nMax(textX + ImGui::CalcTextSize(name).x,
                                nMin.y + lineH);
                    if (ImGui::IsWindowHovered() &&
                        ImGui::IsMouseHoveringRect(nMin, nMax)) {
                        /* The full address, as the detail pane gives it:
                         * a resolved host name alone would hide it. */
                        char addr[sizeof(e.hostName) + sizeof(e.address) + 16];
                        char hostPort[sizeof(e.address) + 16];
                        formatServerAddressHostPort(e.address, e.port, hostPort,
                                                    sizeof(hostPort));
                        if (e.hostName[0] != '\0') {
                            SDL_snprintf(addr, sizeof(addr), "%s (%s)",
                                         e.hostName, hostPort);
                        } else {
                            SDL_snprintf(addr, sizeof(addr), "%s", hostPort);
                        }
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(addr);
                        if (e.serverDescription[0] != '\0') {
                            ImGui::PushTextWrapPos(
                                ImGui::GetFontSize() * 28.0f);
                            ImGui::TextUnformatted(e.serverDescription);
                            ImGui::PopTextWrapPos();
                        }
                        ImGui::EndTooltip();
                    }
                }

                /* Game-type abbreviation, right-aligned under the ping, and
                   the name of the visibility set just left of it. The set is
                   what a player picks a game by as much as the map is, so it
                   goes on the row rather than only in the detail pane - the
                   same word the lobby's dropdown shows, worked out from the
                   game's own advertised rules. Laid out before the map line
                   so that line can be stopped short of it. */
                const char *gt = gameTypeAbbr(e.game);
                float gtW = ImGui::CalcTextSize(gt).x;
                float visLeft = textRight - gtW;
                char visLbl[96];
                SDL_snprintf(visLbl, sizeof(visLbl), "%s",
                             serverEntryPresetName(e));
                /* Never more than a third of the row: a long set name must
                   not push the map name off its own line. */
                browserClampText(visLbl, sizeof(visLbl), rowW * 0.33f);
                if (visLbl[0] != '\0') {
                    float visW = ImGui::CalcTextSize(visLbl).x;
                    visLeft -= (8.0f * s) + visW;
                    dl->AddText(ImVec2(visLeft, p0.y + pad + lineH),
                                ImGui::GetColorU32(ImGuiCol_TextDisabled),
                                visLbl);
                    /* The label is painted into the row's draw list rather
                       than laid out as an item, so the hover is asked of its
                       own rectangle. The row's Selectable covers everything,
                       and a tooltip hung off that would follow the mouse
                       across the ping and the map name too. */
                    ImVec2 vMin(visLeft, p0.y + pad + lineH);
                    ImVec2 vMax(visLeft + visW, vMin.y + lineH);
                    if (ImGui::IsWindowHovered() &&
                        ImGui::IsMouseHoveringRect(vMin, vMax)) {
                        ImGui::SetTooltip("%s",
                                          visibilityHoverText(e).c_str());
                    }
                }

                /* Map line with ranked (*) / random (rnd) markers, then the
                 * scenario after " · " and the mods after it: one mod by
                 * name, more as a count. Sized for the map and its markers
                 * (MAP_STR_SIZE + 32), " · " and a 63-byte scenario name
                 * (4 + 63), and " + " and a 63-byte mod name (3 + 63), which
                 * also holds " " and the formatted count. */
                char mapLine[MAP_STR_SIZE + 32 + 4 + (DISCOVERY_SCRIPT_NAME_LEN - 1)
                             + 3 + (DISCOVERY_SCRIPT_NAME_LEN - 1)];
                char rndMark[24] = "";
                if (e.randomMap)
                    SDL_snprintf(rndMark, sizeof(rndMark), " (%s)",
                                 langGetText(STR_DLGBROWSER_RND_ABBR));
                SDL_snprintf(mapLine, sizeof(mapLine), "%s%s%s", e.mapName,
                             e.ranked ? " *" : "", rndMark);
                if (e.scenarioName[0] != '\0') {
                    SDL_strlcat(mapLine, " · ", sizeof(mapLine));
                    SDL_strlcat(mapLine, e.scenarioName, sizeof(mapLine));
                }
                if (e.modCount == 1) {
                    SDL_strlcat(mapLine, " + ", sizeof(mapLine));
                    SDL_strlcat(mapLine, e.modNames[0], sizeof(mapLine));
                } else if (e.modCount > 1) {
                    MessageArgs modArgs = {};
                    modArgs.number = e.modCount;
                    SDL_strlcat(mapLine, " ", sizeof(mapLine));
                    SDL_strlcat(mapLine,
                                langGetTextFmt(STR_DLGBROWSER_MODS_MORE, &modArgs),
                                sizeof(mapLine));
                }
                browserClampText(mapLine, sizeof(mapLine),
                                 visLeft - (8.0f * s) - textX);
                dl->AddText(ImVec2(textX, p0.y + pad + lineH),
                            ImGui::GetColorU32(ImGuiCol_TextDisabled), mapLine);

                /* Ping, right-aligned on the first line (string/colour/pingLeft
                 * were computed above so the name could be clamped not to
                 * overlap it). */
#ifndef __EMSCRIPTEN__
                dl->AddText(ImVec2(pingLeft, p0.y + pad),
                            ImGui::GetColorU32(pcol), pingStr);
#endif

                /* Players X/cap in the left gutter, under the flag. A
                 * scenario's human cap counts humans against it. */
                {
                    int cap = e.maxPlayers > 0 ? e.maxPlayers : MAX_TANKS;
                    char pc[24];
                    if (e.scenarioMaxPlayers > 0) {
                        SDL_snprintf(pc, sizeof(pc), "%d/%d", e.numHumans, e.scenarioMaxPlayers);
                    } else {
                        SDL_snprintf(pc, sizeof(pc), "%d/%d", (int)e.numPlayers, cap);
                    }
                    dl->AddText(ImVec2(contentX, p0.y + pad + lineH),
                                ImGui::GetColorU32(ImGuiCol_TextDisabled), pc);
                }

                dl->AddText(ImVec2(textRight - gtW, p0.y + pad + lineH),
                            ImGui::GetColorU32(ImGuiCol_TextDisabled), gt);

                ImGui::SetCursorScreenPos(pEnd);
                ImGui::PopID();
            }   /* for each visible server */
            /* The per-row flag image advances the layout cursor, which each row
             * rewinds to pEnd; anchor the final rewind with a zero-size item so
             * ImGui doesn't read it as a boundary-extending SetCursorPos. */
            ImGui::Dummy(ImVec2(0.0f, 0.0f));
        }       /* serversMtx scope */
        ImGui::EndChild();

        ImGui::SameLine();

        /* Snapshot the selected entry under the lock so the detail pane can
         * render without holding serversMtx across the ImGui calls. */
        bool haveSel = false;
        ServerEntry sel;
        {
            std::lock_guard<std::mutex> lock(serversMtx);
            if (selectedItem >= 0 && selectedItem < (int)servers.size()) {
                sel = servers[selectedItem];
                haveSel = true;
            }
        }
        previewEnlargeReady = false;

        /* ---- Right: selection detail pane ---- */
        /* Flattened into the parent nav plane so a controller reaches the
         * detail fields and the enlarge-preview button in one step. */
        ImGui::BeginChild("##DetailPane", ImVec2(0, listH),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
        if (!haveSel) {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", langGetText(STR_DLGBROWSER_SELECT_SERVER));
        } else {
            /* Preview is a modest fixed thumbnail on the left; the key fields
             * sit to its right (added after EndChild below). Capped so the
             * field table beside it fits at the default window size. */
            float boxSize = listH * 0.5f;
            float maxBox  = 160.0f * s;
            if (boxSize > maxBox) boxSize = maxBox;
            if (boxSize < 80.0f)  boxSize = 80.0f;
            ImGui::BeginChild("##MapPreview", ImVec2(boxSize, boxSize),
                              ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
            {
                /* Breaks the text at spaces into lines that fit the box and
                 * centres each one, so a message wider than the thumbnail
                 * wraps instead of running off both edges. A single word
                 * wider than the box gets a line to itself. */
                auto centeredDimmed = [](const char *txt) {
                    ImVec2 av = ImGui::GetContentRegionAvail();
                    ImVec2 origin = ImGui::GetCursorPos();
                    std::vector<std::string> lines;
                    std::string cur;
                    const char *p = txt;
                    while (*p != '\0') {
                        while (*p == ' ') ++p;
                        if (*p == '\0') break;
                        const char *w = p;
                        while (*p != '\0' && *p != ' ') ++p;
                        std::string word(w, p);
                        std::string trial = cur.empty() ? word : cur + " " + word;
                        if (!cur.empty() &&
                            ImGui::CalcTextSize(trial.c_str()).x > av.x) {
                            lines.push_back(cur);
                            cur = word;
                        } else {
                            cur = trial;
                        }
                    }
                    if (!cur.empty()) lines.push_back(cur);
                    float lineH = ImGui::GetTextLineHeightWithSpacing();
                    float y = origin.y + (av.y - lineH * (float)lines.size()) * 0.5f;
                    if (y < origin.y) y = origin.y;
                    for (const std::string &ln : lines) {
                        float lw = ImGui::CalcTextSize(ln.c_str()).x;
                        float x = origin.x + (av.x - lw) * 0.5f;
                        if (x < origin.x) x = origin.x;
                        ImGui::SetCursorPos(ImVec2(x, y));
                        ImGui::TextDisabled("%s", ln.c_str());
                        y += lineH;
                    }
                };

                if (sel.mapMd5[0] == '\0') {
                    /* Random/unknown map — nothing to fetch. */
                    centeredDimmed(langGetText(STR_DLGBROWSER_PREVIEW_UNAVAIL));
                } else {
#ifdef __EMSCRIPTEN__
                    /* The map fetch (map_preview_fetch.cpp) runs
                     * wbnMapFetchByMd5 on worker threads, and the web build
                     * has neither, so a listed game shows no preview. */
                    centeredDimmed(langGetText(STR_DLGBROWSER_PREVIEW_UNAVAIL));
#else
                    mapPreviewFetchRequest(sel.mapMd5);
                    const uint8_t *bytes = nullptr;
                    size_t len = 0;
                    MapPreviewFetchState st =
                        mapPreviewFetchTryGet(sel.mapMd5, &bytes, &len);

                    if (st == MapPreviewFetchState::Pending) {
                        centeredDimmed(langGetText(STR_DLGNEWS_LOADING));
                    } else if (st == MapPreviewFetchState::Unavailable) {
                        centeredDimmed(langGetText(STR_DLGBROWSER_PREVIEW_UNAVAIL));
                    } else {
                        /* Ready: (re)load only when the selected md5 changed,
                         * so the same map isn't reconverted every frame. */
                        if (previewView != nullptr &&
                            strcmp(loadedPreviewMd5, sel.mapMd5) != 0) {
                            int compLen = 0;
                            BYTE *comp = clientMapConvertFileToCompressed(
                                bytes, (int)len, &compLen);
                            loadedPreviewOk =
                                (comp != nullptr) &&
                                mapPreviewViewLoadCompressed(previewView, comp, compLen);
                            /* Keep the compressed bytes for the click-to-zoom
                             * popup, then free the raw malloc. */
                            if (comp != nullptr && loadedPreviewOk && compLen > 0)
                                loadedPreviewComp.assign(comp, comp + compLen);
                            else
                                loadedPreviewComp.clear();
                            if (comp) free(comp);
                            /* Record the md5 even on conversion failure so a
                             * bad map isn't reconverted every frame. */
                            SDL_strlcpy(loadedPreviewMd5, sel.mapMd5,
                                        sizeof(loadedPreviewMd5));
                        }

                        /* Drive the deferred build every frame a map is loaded:
                         * the widget only becomes ready as a result of a
                         * RenderOffscreen call, so gating the call on IsReady
                         * would never let it start. Display once the texture
                         * exists. */
                        if (previewView != nullptr && loadedPreviewOk &&
                            strcmp(loadedPreviewMd5, sel.mapMd5) == 0) {
                            /* Reserve a line for the caption so the static
                             * thumbnail fills the box without a scrollbar. */
                            ImVec2 av = ImGui::GetContentRegionAvail();
                            int boxW = (int)av.x;
                            int boxH = (int)(av.y - ImGui::GetTextLineHeightWithSpacing());
                            if (boxW < 1) boxW = 1;
                            if (boxH < 1) boxH = 1;
                            mapPreviewViewRenderOffscreen(previewView, renderer,
                                                          boxW, boxH);
                            SDL_Texture *tex = mapPreviewViewGetTexture(previewView);
                            if (tex != nullptr) {
                                previewEnlargeReady = !loadedPreviewComp.empty();
                                ImVec2 imgPos = ImGui::GetCursorScreenPos();
                                ImGui::Image((ImTextureID)tex,
                                             ImVec2((float)boxW, (float)boxH));
                                /* Click the thumbnail to open the zoomable
                                 * read-only popup. The popup self-frames from
                                 * the map data on its first offscreen frame,
                                 * so full-map bounds are fine here. In 3D a
                                 * drag moves the map and the wheel zooms it,
                                 * so the click is a press let go in place;
                                 * flat, the thumbnail stays a still picture
                                 * and any press opens the popup. */
                                bool clicked;
                                ImGui::SetCursorScreenPos(imgPos);
                                ImGui::SetNextItemAllowOverlap();
                                ImGui::InvisibleButton("##gbPreview",
                                                       ImVec2((float)boxW, (float)boxH));
                                bool hovered = ImGui::IsItemHovered();
                                if (mapPreviewViewIs3d(previewView)) {
                                    MapPreviewInputOpts opts = { true, true, true, false };
                                    mapPreviewViewHandleInput(previewView, hovered, &opts);
                                    clicked = mapPreviewViewTakeClick(previewView);
                                } else {
                                    if (hovered)
                                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                                    clicked = ImGui::IsItemClicked();
                                }
                                if (mapPreviewViewDrawControls(previewView, imgPos.x, imgPos.y,
                                                               (float)boxW, (float)boxH))
                                    clicked = false;
                                if (clicked && loadedPreviewOk &&
                                    !loadedPreviewComp.empty()) {
                                    mapPreviewPopupOpenCompressed(
                                        loadedPreviewComp.data(),
                                        (int)loadedPreviewComp.size(),
                                        0, 0, 255, 255);
                                }
                                if (!uiShouldUseControllerMode())
                                    ImGui::TextDisabled("%s", langGetText(STR_DLGBROWSER_PREVIEW_ENLARGE));
                            } else {
                                /* Build not finished this frame — try again next frame. */
                                centeredDimmed(langGetText(STR_DLGNEWS_LOADING));
                            }
                        } else {
                            centeredDimmed(langGetText(STR_DLGBROWSER_PREVIEW_UNAVAIL));
                        }
                    }
#endif
                }
            }
            ImGui::EndChild();

            /* Key fields sit in a group to the right of the preview box. */
            ImGui::SameLine();
            ImGui::BeginGroup();
            {
                /* Label cells carry the theme accent; values stay normal text.
                 * Columns separate label from value, so the label text drops the
                 * trailing colon. */
                const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
                auto label = [&](const char *t) { ImGui::TextColored(accent, "%s", t); };

                if (ImGui::BeginTable("##gbdetail", 2, ImGuiTableFlags_SizingFixedFit)) {
                    /* Server — the host's name and, under it, the
                     * description, wrapped like the scenario's. Only when
                     * the host set either; then the address follows on its
                     * own row, since the list row shows the name instead. */
                    if (sel.serverName[0] != '\0' || sel.serverDescription[0] != '\0') {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGBROWSER_COL_SERVER));
                        ImGui::TableSetColumnIndex(1);
                        if (sel.serverName[0] != '\0') {
                            ImGui::TextUnformatted(sel.serverName);
                        }
                        if (sel.serverDescription[0] != '\0') {
                            ImGui::PushTextWrapPos(ImGui::GetWindowContentRegionMax().x);
                            ImGui::TextUnformatted(sel.serverDescription);
                            ImGui::PopTextWrapPos();
                        }

                        char addr[sizeof(sel.hostName) + sizeof(sel.address) + 16];
                        char hostPort[sizeof(sel.address) + 16];
                        formatServerAddressHostPort(sel.address, sel.port,
                                                    hostPort, sizeof(hostPort));
                        if (sel.hostName[0] != '\0') {
                            SDL_snprintf(addr, sizeof(addr), "%s (%s)",
                                         sel.hostName, hostPort);
                        } else {
                            SDL_snprintf(addr, sizeof(addr), "%s", hostPort);
                        }
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGBROWSER_ADDRESS));
                        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(addr);
                    }

                    /* Type */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGBROWSER_COL_TYPE));
                    ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(gameTypeStr(sel.game));

                    /* Map — in full and wrapped, since the list row clamps
                     * it. Ranked and random show as badges further down. */
                    if (sel.mapName[0] != '\0') {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGBROWSER_COL_MAP));
                        ImGui::TableSetColumnIndex(1);
                        ImGui::PushTextWrapPos(ImGui::GetWindowContentRegionMax().x);
                        ImGui::TextUnformatted(sel.mapName);
                        ImGui::PopTextWrapPos();
                    }

                    /* Scenario — its name, and under it the description once
                     * the server's own reply has brought one. A tracker row
                     * has the name at once and shows an ellipsis until then.
                     * The description wraps at the pane's right edge. */
                    if (sel.scenarioName[0] != '\0') {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGGAMEINFO_SCRIPTED));
                        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(sel.scenarioName);
                        if (!sel.hasScriptReply) {
                            ImGui::TextDisabled("…");
                        } else if (sel.scenarioDescription[0] != '\0') {
                            ImGui::PushTextWrapPos(ImGui::GetWindowContentRegionMax().x);
                            ImGui::TextUnformatted(sel.scenarioDescription);
                            ImGui::PopTextWrapPos();
                        }
                    }

                    /* Mods — the names that run, joined and wrapped. */
                    if (sel.modCount > 0) {
                        std::string mods;
                        for (int m = 0; m < sel.modCount; m++) {
                            if (m > 0) mods += ", ";
                            mods += sel.modNames[m];
                        }
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGBROWSER_MODS));
                        ImGui::TableSetColumnIndex(1);
                        ImGui::PushTextWrapPos(ImGui::GetWindowContentRegionMax().x);
                        ImGui::TextUnformatted(mods.c_str());
                        ImGui::PopTextWrapPos();
                    }

                    /* Version */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGBROWSER_COL_VER));
                    ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(sel.version);

                    /* Hidden mines */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGGAMESETUP_HIDDENMINES_SHORT));
                    ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(langGetText(sel.mines ? STR_YES : STR_NO));

                    /* AI */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGGAMEINFO_AILABEL));
                    {
                        int aiStr = STR_NO;
                        if      (sel.ai == aiYes)          aiStr = STR_YES;
                        else if (sel.ai == aiYesAdvantage) aiStr = STR_DLGGAMEINFO_AIADV;
                        else if (sel.ai == aiFull)         aiStr = STR_DLGGAMEINFO_FULLADV;
                        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(langGetText(aiStr));
                    }

                    /* Players — count / cap, AI-player split when rich.
                     * Plain "Players" label: STR_DLGGAMEINFO_NUMPLAYERS is a
                     * {number} format template, not a usable label. */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGPLAYERS_TITLE));
                    {
                        char pbuf[96];
                        int cap = sel.maxPlayers > 0 ? sel.maxPlayers : MAX_TANKS;
                        /* A scenario's human cap counts humans against it. */
                        int n = (sel.scenarioMaxPlayers > 0)
                                    ? SDL_snprintf(pbuf, sizeof(pbuf), "%d/%d", sel.numHumans, sel.scenarioMaxPlayers)
                                    : SDL_snprintf(pbuf, sizeof(pbuf), "%d/%d", (int)sel.numPlayers, cap);
                        if (sel.hasRichInfo && sel.numBots > 0 &&
                            n > 0 && (size_t)n < sizeof(pbuf)) {
                            MessageArgs aiArgs = {};
                            aiArgs.number = sel.numBots;
                            SDL_snprintf(pbuf + n, sizeof(pbuf) - (size_t)n, " %s",
                                         langGetTextFmt(STR_DLGBROWSER_AI_PLAYERS, &aiArgs));
                        }
                        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(pbuf);
                    }

                    /* Bases — free/total when the total is known. */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGBROWSER_COL_BASES));
                    {
                        char vbuf[32];
                        if (sel.numBases > 0)
                            SDL_snprintf(vbuf, sizeof(vbuf), "%u/%u", sel.freeBases, sel.numBases);
                        else
                            SDL_snprintf(vbuf, sizeof(vbuf), "%u", sel.freeBases);
                        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(vbuf);
                    }

                    /* Pillboxes — free/total when the total is known. */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_TABLET_PILLBOXES));
                    {
                        char vbuf[32];
                        if (sel.numPills > 0)
                            SDL_snprintf(vbuf, sizeof(vbuf), "%u/%u", sel.freePills, sel.numPills);
                        else
                            SDL_snprintf(vbuf, sizeof(vbuf), "%u", sel.freePills);
                        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(vbuf);
                    }

                    /* Time limit */
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); label(langGetText(STR_DLGGAMESETUP_TIMELIMIT_SHORT));
                    {
                        char tbuf[32];
                        const char *timeVal;
                        if (sel.timeLimit) {
                            SDL_snprintf(tbuf, sizeof(tbuf), "%d", sel.timeMinutes);
                            timeVal = tbuf;
                        } else {
                            timeVal = langGetText(STR_DLGGAMEINFO_UNLIMITED);
                        }
                        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(timeVal);
                    }

                    /* New players — rich info only. */
                    if (sel.hasRichInfo) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); label(langGetText(STR_ALLOW_NEW_PLAYERS));
                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextUnformatted(langGetText(sel.allowNewPlayers ? STR_YES : STR_NO));
                    }

                    /* Smart pings — rich info only, like the row above. The
                     * broadcast INFO packet has no room for the flag, so a
                     * server found that way would otherwise read Yes on a
                     * field it never reported. The stored value is the
                     * negative one; the row asks the positive question. */
                    if (sel.hasRichInfo) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        label(langGetText(STR_DLGLOBBY_SMART_PINGS_CB));
                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextUnformatted(
                            langGetText(sel.smartPingsOff ? STR_NO : STR_YES));
                    }

                    /* Voice — drawn for every server, not only rich-info ones
                     * like the row above. Both the INFO flag bits and the
                     * WinBolo.net JSON define an absent value as on, so On is
                     * this server's real answer rather than a stand-in.
                     * Proximity shares the plain speaker with On; the word
                     * carries the difference. */
                    {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        label(langGetText(STR_DLGSETTINGS_HOSTING_VOICE));
                        ImGui::TableSetColumnIndex(1);
                        SDL_Texture *voiceTex = (sel.voiceMode == serverVoiceOff)
                                                    ? s_voiceMutedIcon : s_voiceIcon;
                        if (voiceTex) {
                            const float glyphH = ImGui::GetTextLineHeight();
                            ImGui::Image((ImTextureID)voiceTex, ImVec2(glyphH, glyphH));
                            ImGui::SameLine(0.0f, 4.0f);
                        }
                        langid voiceStr = STR_DLGSETTINGS_HOSTING_VOICE_ON;
                        if (sel.voiceMode == serverVoiceOff) {
                            voiceStr = STR_DLGSETTINGS_HOSTING_VOICE_OFF;
                        } else if (sel.voiceMode == serverVoiceProximity) {
                            voiceStr = STR_DLGSETTINGS_HOSTING_VOICE_PROXIMITY;
                        }
                        ImGui::TextUnformatted(langGetText(voiceStr));
                    }

                    /* Visibility - the name of the rule set the game runs,
                     * the same word the lobby's dropdown shows. Last in the
                     * block because it is the newest row and nothing above
                     * groups with it. Drawn for every server, not only
                     * rich-info ones: a game that advertised nothing is named
                     * Classic, which is what it plays like, and the hover
                     * says the rules were not reported. */
                    {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        label(langGetText(STR_DLGLOBBY_VISIBILITY_LBL));
                        bool visHovered = ImGui::IsItemHovered();
                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextUnformatted(serverEntryPresetName(sel));
                        /* Either cell answers for the row: the label and the
                         * value are separate items, so the hover is asked of
                         * both rather than of a row, which is not an item. */
                        if (visHovered || ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s",
                                              visibilityHoverText(sel).c_str());
                        }
                    }

                    ImGui::EndTable();
                }

                /* Active-only badges: password + rich flags, on one line. */
                {
                    std::string badges;
                    auto addBadge = [&](const char *t) {
                        if (!badges.empty()) badges += "  ·  ";
                        badges += t;
                    };
                    if (sel.password) addBadge(langGetText(STR_DLGBROWSER_LOCK_PASSWORD));
                    if (sel.hasRichInfo) {
                        if (sel.ranked)    addBadge(langGetText(STR_DLGLOBBY_RANKED));
                        if (sel.randomMap) addBadge(langGetText(STR_MAPCHOOSER_RANDOMMAP));
                        if (sel.autoLock)  addBadge(langGetText(STR_DLGBROWSER_AUTOLOCK_HINT));
                    }
                    if (!badges.empty()) {
                        ImGui::TextDisabled("%s", badges.c_str());
                    }
                }
            }
            ImGui::EndGroup();
            ImGui::Spacing();

            /* Roster — WBN-only; LAN rows carry no player names. */
            ImGui::Separator();
            ImGui::TextDisabled("%s", langGetText(STR_DLGBROWSER_WBN_PLAYERS));
            if (sel.players.empty()) {
                ImGui::TextDisabled("—");
            } else {
                for (const auto &nm : sel.players) {
                    ImGui::TextUnformatted(nm.c_str());
                }
            }
        }
        ImGui::EndChild();

        ImGui::Spacing();

        /* ---- Filters row ---- */
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(langGetText(STR_DLGBROWSER_FILTER));
            ImGui::SameLine();

            ImGui::SetNextItemWidth(130.0f * s);
            const char *gameTypes[] = {
                langGetText(STR_DLGBROWSER_FILTER_ALLTYPES),
                langGetText(STR_DLGGAMEINFO_OPEN),
                langGetText(STR_DLGGAMEINFO_TOURN),
                langGetText(STR_DLGGAMESETUP_STRICT_SHORT),
                langGetText(STR_DLGGAMEINFO_SCRIPTED),
            };
            int gtIdx = (filterGameType < 0) ? 0 : filterGameType;
            if (ImGui::Combo("##filterType", &gtIdx, gameTypes, 5)) {
                filterGameType = (gtIdx == 0) ? -1 : gtIdx;
            }

            ImGui::SameLine();
            ImGui::Checkbox(langGetText(STR_DLGBROWSER_FILTER_UNLOCKED), &filterLocked);

            ImGui::SameLine();
            ImGui::SetNextItemWidth(130.0f * s);
            const char *lobbyOpts[] = {
                langGetText(STR_DLGBROWSER_FILTER_ALLLOBBY),
                langGetText(STR_DLGBROWSER_FILTER_INLOBBY),
                langGetText(STR_DLGBROWSER_FILTER_INGAME),
            };
            /* index 0=All(-1), 1=In lobby(lobbyStatus 1), 2=In game(lobbyStatus 0) */
            int lobbyIdx = (filterLobby < 0) ? 0 : (filterLobby == 1 ? 1 : 2);
            if (ImGui::Combo("##filterLobby", &lobbyIdx, lobbyOpts, 3)) {
                filterLobby = (lobbyIdx == 0) ? -1 : (lobbyIdx == 1 ? 1 : 0);
            }

            if (useTracker) {
                const char *arLabel = langGetText(STR_DLGBROWSER_AUTO_REFRESH);
                float cbW = ImGui::CalcTextSize(arLabel).x + ImGui::GetFrameHeight()
                          + ImGui::GetStyle().ItemInnerSpacing.x;
                float rightX = ImGui::GetContentRegionMax().x - cbW;
                ImGui::SameLine();
                if (ImGui::GetCursorPosX() < rightX) ImGui::SetCursorPosX(rightX);
                ImGui::Checkbox(arLabel, &autoRefreshEnabled);
            }
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        /* ---- Status bar ---- */
        {
            ImGui::TextUnformatted(statusLineText());

            /* Status-dot legend, trailing the status text on the same line. */
            auto legendDot = [&](const ImVec4 &col, bool filled, const char *txt) {
                ImVec2 p = ImGui::GetCursorScreenPos();
                float lh = ImGui::GetTextLineHeight();
                float r = lh * 0.30f;
                ImVec2 c(p.x + r + 1.0f, p.y + lh * 0.5f);
                ImDrawList *ld = ImGui::GetWindowDrawList();
                if (filled) ld->AddCircleFilled(c, r, ImGui::GetColorU32(col));
                else        ld->AddCircle(c, r, ImGui::GetColorU32(col), 0, 1.5f);
                ImGui::Dummy(ImVec2(r * 2.0f + 4.0f, lh));
                ImGui::SameLine(0.0f, 4.0f);
                ImGui::TextDisabled("%s", txt);
            };
#if BOLO_MOBILE
            iosLegPlace(IOS_LEG_LOBBY);
#else
            ImGui::SameLine(0.0f, 16.0f * s);
#endif
            legendDot(dotGreen,  true,  langGetText(STR_DLGBROWSER_ST_LOBBY));
#if BOLO_MOBILE
            iosLegPlace(IOS_LEG_INGAME);
#else
            ImGui::SameLine(0.0f, 16.0f * s);
#endif
            legendDot(dotOrange, true,  langGetText(STR_DLGBROWSER_ST_INGAME));
#if BOLO_MOBILE
            iosLegPlace(IOS_LEG_LOCKED);
#else
            ImGui::SameLine(0.0f, 16.0f * s);
#endif
            legendDot(dotRed,    true,  langGetText(STR_DLGBROWSER_ST_LOCKED));
            /* A grey dot is a server that did not answer the ping, which the
             * web never sends. */
#ifndef __EMSCRIPTEN__
#if BOLO_MOBILE
            iosLegPlace(IOS_LEG_NORESP);
#else
            ImGui::SameLine(0.0f, 16.0f * s);
#endif
            legendDot(dotGrey,   false, langGetText(STR_DLGBROWSER_ST_NORESP));
#endif
        }

        ImGui::Spacing();

        /* Modal popup IDs (built once per frame, used by both Open and Begin) */
        char errPopupId[64];
        SDL_snprintf(errPopupId, sizeof(errPopupId), "%s##gb", langGetText(STR_ERR_TITLE));
        if (wantNeedNamePopup)
            ImGui::OpenPopup(errPopupId);
        char setNamePopupId[64];
        SDL_snprintf(setNamePopupId, sizeof(setNamePopupId), "%s##gb", langGetText(STR_DLGSETPLAYERNAME_TITLE));

        /* ---- Button row ---- */
        float btnW = 110.0f * s;
        float btnH = 28.0f * s;
        {
#ifndef __EMSCRIPTEN__
            bool hasSelection = (selectedItem >= 0 && selectedItem < (int)servers.size());
#endif

            /* Controller mode draws the bound A/B glyphs inline, left of the
             * primary buttons (A = Join, B = Cancel). Glyph height matches the
             * button frame height so the row height is unchanged. */
            const bool  padLegend = uiShouldUseControllerMode();
            const float glyphH    = ImGui::GetFrameHeight();
            auto glyphInline = [&](const char *action) {
                if (!padLegend) return;
                SDL_Texture *g = glyphForActionAuto(action);
                if (g) {
                    ImGui::Image((ImTextureID)g, ImVec2(glyphH, glyphH));
                    ImGui::SameLine(0.0f, 4.0f);
                }
            };

            /* Join — A glyph before the disabled-state guard so it isn't dimmed. */
            glyphInline(SI_ACTION_MENU_ACCEPT);
#ifdef __EMSCRIPTEN__
            /* Signed out, the button signs in and comes back to the finder,
             * whatever is selected. Otherwise it is Join, disabled while the
             * account check is out or the selected row cannot be joined. */
            if (account == FINDER_ACCOUNT_SIGNED_OUT) {
                const char *signInLabel = langGetText(STR_DLGBROWSER_SIGNIN_TO_JOIN);
                float signInW = ImGui::CalcTextSize(signInLabel).x
                              + ImGui::GetStyle().FramePadding.x * 2.0f;
                if (signInW < btnW) signInW = btnW;
                if (ImGui::Button(signInLabel, ImVec2(signInW, btnH))) {
                    wasmAccountSignInToFinder();
                }
                imguiHandOnHover();
                /* Beside it, Play as guest: for a row that can be joined and
                 * whose host lets logged-out web players in. The page asks
                 * for a guest name before it connects. */
                ImGui::SameLine();
                const bool canGuest =
                    selectedItem >= 0 && selectedItem < (int)servers.size() &&
                    finderRowJoinable(servers[selectedItem]) &&
                    servers[selectedItem].allowGuests;
                const char *guestLabel = langGetText(STR_WEB_GUEST_PLAY);
                float guestW = ImGui::CalcTextSize(guestLabel).x
                             + ImGui::GetStyle().FramePadding.x * 2.0f;
                if (guestW < btnW) guestW = btnW;
                if (!canGuest) ImGui::BeginDisabled();
                if (ImGui::Button(guestLabel, ImVec2(guestW, btnH))) {
                    wasmFinderJoin(servers[selectedItem].serverKey, true);
                    result = (int)openUdpJoin;
                    running = false;
                }
                imguiHandOnHover();
                if (!canGuest) ImGui::EndDisabled();
            } else {
                const bool canJoin =
                    account == FINDER_ACCOUNT_SIGNED_IN &&
                    selectedItem >= 0 && selectedItem < (int)servers.size() &&
                    finderRowJoinable(servers[selectedItem]);
                if (!canJoin) ImGui::BeginDisabled();
                if (ImGui::Button(langGetText(STR_DLGTCP_JOIN), ImVec2(btnW, btnH))) {
                    wasmFinderJoin(servers[selectedItem].serverKey, false);
                    result = (int)openUdpJoin;
                    running = false;
                }
                imguiHandOnHover();
                if (!canJoin) ImGui::EndDisabled();
            }
#else
            if (!hasSelection) ImGui::BeginDisabled();

#if BOLO_MOBILE
            if (ImGui::Button(langGetText(STR_DLGTCP_JOIN),
                              ImVec2(iosBtnW(langGetText(STR_DLGTCP_JOIN)), btnH))) {
#else
            if (ImGui::Button(langGetText(STR_DLGTCP_JOIN), ImVec2(btnW, btnH))) {
#endif
                const ServerEntry &e = servers[selectedItem];
                /* No version-equality gate — the pre-flight info-request
                 * inside gameFrontSetDlgState(openUdpJoin) surfaces a
                 * localized "Server is version X, you have Y" error if
                 * the build mismatches. */
                char playerName[PLAYER_NAME_LEN];
                gameFrontGetPlayerName(playerName);
                if (strlen(playerName) == 0) {
                    errorMsg = langGetText(STR_DLGBROWSER_ERR_NEEDNAME);
                    ImGui::OpenPopup(errPopupId);
                } else {
                    gameFrontSetUdpOptions(playerName, (char *)e.address, e.port, 0);
                    gameFrontSetAIType(e.ai);
                    gameFrontSetDlgState(openUdpJoin);
                    result = (int)openUdpJoin;
                    running = false;
                }
            }
            imguiHandOnHover();
            if (!hasSelection) ImGui::EndDisabled();
#endif

#if !defined(__EMSCRIPTEN__)
            /* Spectate — beside Join. Enabled only when the selected server
             * advertises spectator support. Unlike Join it needs no player
             * name: a spectator is tankless and read-only, so the name guard
             * is deliberately skipped. The spectator host is logviewer-side:
             * the modal viewer on the desktop, the reel on iOS and Android
             * (mobile_spectator.cpp). The web client has neither, which
             * matches the openSpectate case. */
#if BOLO_MOBILE
            iosPlace(IOS_BTN_SPECTATE);
            const float spectateW = iosBtnW(langGetText(STR_DLGBROWSER_SPECTATE));
#else
            ImGui::SameLine();
            const float spectateW = btnW;
#endif
            const bool canSpectate =
                hasSelection && servers[selectedItem].allowSpectators;
            if (!canSpectate) ImGui::BeginDisabled();
            if (ImGui::Button(langGetText(STR_DLGBROWSER_SPECTATE), ImVec2(spectateW, btnH))) {
                const ServerEntry &e = servers[selectedItem];
                char playerName[PLAYER_NAME_LEN];
                gameFrontGetPlayerName(playerName);
                /* Stash the target the same way Join does; the openSpectate
                 * case reads it back to drive clientSimConnectUdp. */
                gameFrontSetUdpOptions(playerName, (char *)e.address, e.port, 0);
                gameFrontSetDlgState(openSpectate);
                result = (int)openSpectate;
                running = false;
            }
            imguiHandOnHover();
            if (!canSpectate) ImGui::EndDisabled();
#endif

            /* Controller-only: a pad can't reliably reach the preview-overlay
             * enlarge button across the detail pane, so expose enlarge as a
             * first-class footer action. Disabled until the selected server has
             * a loaded preview. */
            if (uiShouldUseControllerMode()) {
#if BOLO_MOBILE
                iosPlace(IOS_BTN_ENLARGE);
                const float enlargeW = iosBtnW(langGetText(STR_DLGBROWSER_ENLARGE_BTN));
#else
                ImGui::SameLine();
                const float enlargeW = btnW;
#endif
                if (!previewEnlargeReady) ImGui::BeginDisabled();
                if (ImGui::Button(langGetText(STR_DLGBROWSER_ENLARGE_BTN), ImVec2(enlargeW, btnH))
                    && !loadedPreviewComp.empty()) {
                    mapPreviewPopupOpenCompressed(loadedPreviewComp.data(),
                                                  (int)loadedPreviewComp.size(),
                                                  0, 0, 255, 255);
                }
                imguiHandOnHover();
                if (!previewEnlargeReady) ImGui::EndDisabled();
            }

            /* Rejoin, New Game, Player Name and Manual Connect are left off the
             * web: it hosts nothing, has no address entry, and a web join
             * loads a page of its own that picks its own name, so neither a
             * rejoin nor the name set here would reach it. */
#ifndef __EMSCRIPTEN__
            /* Rejoin */
#if BOLO_MOBILE
            iosPlace(IOS_BTN_REJOIN);
#else
            ImGui::SameLine();
#endif
            if (!hasSelection) ImGui::BeginDisabled();
#if BOLO_MOBILE
            if (ImGui::Button(langGetText(STR_DLGTCP_REJOIN),
                              ImVec2(iosBtnW(langGetText(STR_DLGTCP_REJOIN)), btnH))) {
#else
            if (ImGui::Button(langGetText(STR_DLGTCP_REJOIN), ImVec2(btnW, btnH))) {
#endif
                const ServerEntry &e = servers[selectedItem];
                char playerName[PLAYER_NAME_LEN];
                gameFrontGetPlayerName(playerName);
                if (strlen(playerName) == 0) {
                    errorMsg = langGetText(STR_DLGBROWSER_ERR_NEEDNAME);
                    ImGui::OpenPopup(errPopupId);
                } else {
                    gameFrontSetUdpOptions(playerName, (char *)e.address, e.port, 0);
                    gameFrontSetAIType(e.ai);
                    gameFrontEnableRejoin();
                    gameFrontSetDlgState(openUdpJoin);
                    result = (int)openUdpJoin;
                    running = false;
                }
            }
            imguiHandOnHover();
            if (!hasSelection) ImGui::EndDisabled();

            /* New Game, on both tabs. */
#if BOLO_MOBILE
            const float newGameW = iosBtnW(langGetText(STR_DLGBROWSER_NEWGAME));
            iosPlace(IOS_BTN_NEWGAME);
#else
            const float newGameW = btnW;
            ImGui::SameLine();
#endif
            if (ImGui::Button(langGetText(STR_DLGBROWSER_NEWGAME), ImVec2(newGameW, btnH))) {
                char playerName[PLAYER_NAME_LEN];
                gameFrontGetPlayerName(playerName);
                gameFrontSetUdpOptions(playerName, (char *)"",
                                       gameFrontHostingPort, gameFrontHostingPort);
                openingStates setupState = useTracker ? openInternetSetup : openLanSetup;
                gameFrontSetDlgState(setupState);
                result = (int)setupState;
                running = false;
            }
            imguiHandOnHover();
            if (useTracker) imguiHelpTooltip(langGetText(STR_DLGBROWSER_NEWGAME_PORTFWD_TIP));

            /* Player Name */
#if BOLO_MOBILE
            iosPlace(IOS_BTN_NAME);
            if (ImGui::Button(langGetText(STR_DLGBROWSER_PLAYER_NAME_BTN),
                              ImVec2(iosBtnW(langGetText(STR_DLGBROWSER_PLAYER_NAME_BTN)), btnH))) {
#else
            ImGui::SameLine(0.0f, 20.0f);
            if (ImGui::Button(langGetText(STR_DLGBROWSER_PLAYER_NAME_BTN), ImVec2(btnW + 30.0f * s, btnH))) {
#endif
                gameFrontGetPlayerName(nameEditBuf);
                ImGui::OpenPopup(setNamePopupId);
            }
            imguiHandOnHover();

            /* Manual Connect */
#if BOLO_MOBILE
            iosPlace(IOS_BTN_MANUAL);
#else
            ImGui::SameLine();
#endif
#if BOLO_MOBILE
            if (ImGui::Button(langGetText(STR_DLGBROWSER_MANUAL),
                              ImVec2(iosBtnW(langGetText(STR_DLGBROWSER_MANUAL)), btnH))) {
#else
            if (ImGui::Button(langGetText(STR_DLGBROWSER_MANUAL), ImVec2(btnW, btnH))) {
#endif
                /* Open the existing UDP setup dialog */
                gameFrontSetDlgState(useTracker ? openInternetManual : openLanManual);
                result = useTracker ? (int)openInternetManual : (int)openLanManual;
                running = false;
            }
            imguiHandOnHover();
#endif

            /* Cancel - right-aligned, muted-grey styling per dialog spec.
             * In controller mode a B glyph sits just left of it; shift the
             * right-align origin left by the glyph width so Cancel keeps its
             * exact position and the glyph fits beside it. */
            float cancelX = panelW - btnW - 16.0f * s;
            if (padLegend) cancelX -= glyphH + 4.0f;
#if BOLO_MOBILE
            /* Right-aligned at its own width, on a row of its own when the
             * last row is full (see iosBreak above). */
            const float iosCancelW = iosBtnW(langGetText(STR_CANCEL));
            cancelX = panelW - iosCancelW - 16.0f * s;
            if (padLegend) cancelX -= glyphH + 4.0f;
            if (iosBreak[IOS_BTN_CANCEL]) {
                ImGui::SetCursorPosX(cancelX);
            } else {
                ImGui::SameLine(cancelX);
            }
#else
            ImGui::SameLine(cancelX);
#endif
            glyphInline(SI_ACTION_MENU_CANCEL);
            WBUI::PushCancelStyle();
#if BOLO_MOBILE
            bool cancelClicked = ImGui::Button(langGetText(STR_CANCEL), ImVec2(iosCancelW, btnH));
#else
            bool cancelClicked = ImGui::Button(langGetText(STR_CANCEL), ImVec2(btnW, btnH));
#endif
            WBUI::PopCancelStyle();
            if (cancelClicked || WBUI::CancelKeyPressed()) {
                gameFrontSetDlgState(openWelcome);
                running = false;
            }
            imguiHandOnHover();
        }

        /* ---- Error popup ---- */
        static float s_fadeGbErr = 0.0f;
        static bool s_gbErrOpen = true; s_gbErrOpen = true;
        if (ImGui::BeginPopupModal(errPopupId, &s_gbErrOpen,
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                                imguiPopupFadeAlpha(&s_fadeGbErr));
            ImGui::Text("%s", errorMsg ? errorMsg : "");
            ImGui::Spacing();
            {
                char okBuf[64];
                snprintf(okBuf, sizeof(okBuf), "%s##err", langGetText(STR_OK));
                if (ImGui::Button(okBuf, ImVec2(dialogFontW(80.0f), 0))) {
                    ImGui::CloseCurrentPopup();
                }
                imguiHandOnHover();
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
        }

        /* ---- Set Player Name popup ---- */
        static float s_fadeGbSetName = 0.0f;
        static bool s_gbSetNameOpen = true; s_gbSetNameOpen = true;
        if (ImGui::BeginPopupModal(setNamePopupId, &s_gbSetNameOpen,
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                                imguiPopupFadeAlpha(&s_fadeGbSetName));
            bool wbnActive = gameFrontGetWinbolonetUse();
            ImGui::TextUnformatted(langGetText(STR_DLGSETTINGS_PLAYERNAME));
            ImGui::SameLine(120 * s);
            ImGui::SetNextItemWidth(200 * s);
            if (wbnActive) ImGui::BeginDisabled();
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            bool nameEnter = ImGui::InputText("##nameEdit", nameEditBuf, PLAYER_NAME_LEN,
                                              ImGuiInputTextFlags_EnterReturnsTrue);
            if (wbnActive) ImGui::EndDisabled();
            if (wbnActive) {
                ImGui::TextUnformatted(langGetText(STR_DLGSETNAME_WBN_LOCKED));
            }
            int nameFooter = WBUI::DialogFooter(langGetText(STR_CANCEL),
                                                langGetText(STR_OK),
                                                /*enterConfirms*/ true,
                                                /*showSeparator*/ true,
                                                /*confirmDisabled*/ wbnActive);
            if (nameFooter == WBUI::FOOTER_CONFIRM || (nameEnter && !wbnActive)) {
                gameFrontSetPlayerName(nameEditBuf);
                ImGui::CloseCurrentPopup();
            } else if (nameFooter == WBUI::FOOTER_CANCEL) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
        }

        ImGui::End(); /* ##GameBrowser panel */
        ImGui::End(); /* ##GameBrowserBg host */

        /* Read-only zoom popup (no start-picker): drawn after the panel so it
         * sits on top, before ImGui::Render(). */
        mapPreviewPopupRenderModal(renderer);

        sdl3ImguiView3dSwitchNotice();
        dialogDrawNavOutline();
        keyboardUpdate();   /* controller text entry for this dialog's fields */
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 30, 30, 30, 255);
        SDL_RenderClear(renderer);

        /* Draw map background and semi-transparent overlay */
        if (hasBg) {
            bgGameRenderWithOverlay(bg, renderer, winW, winH);
        }

        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        sdl3DrawDebugFrameDump(); /* the WINBOLO_DEBUG_UI script; nothing without it */
        SDL_RenderPresent(renderer);
        /* sync cloud prefs from menus (login join + debounced upload) */
        if (dialogPumpPrefsMovedWindow(window)) {
            dialogSetWindowSize(window, DIALOG_W, DIALOG_H);
            s = dialogRebuildForWindow(window);
        }
        dialogFrameCapEnd(frameCapStart);
    }

    /* Halt the LAN broadcast search and drop the ping pool's pending
     * work before the dialog returns. Without this, the New Game path
     * that follows opens a fresh UDP server on port 27500, and the
     * still-running broadcast worker sends INFO_REQUESTs that the
     * new server queues ahead of the host's own version-pre-flight
     * discoveryPingServer, racing it past the 5-second recvfrom
     * timeout. resetPings() supersedes anything already popped by a
     * pool worker so its eventual result is dropped; the workers
     * themselves block on their own ephemeral-port sockets and don't
     * touch port 27500, so they don't need to be joined. The web runs no
     * search or ping, so there is nothing to stop.
     *
     * An internet list fetch still in flight is given up on, so the join
     * below takes about a second at most and not the rest of the fetch's
     * 30 s. Its result is dropped: the next refresh starts a new one. */
#ifndef __EMSCRIPTEN__
    searchCancel = 1;
    discoveryAbortBroadcastSearch();
    discoveryAbortMdnsSearch();
    resetPings();
    if (searchThread.joinable()) {
        searchThread.join();
    }
    if (mdnsThread.joinable()) {
        mdnsThread.join();
    }
#endif

    /* Close the shared zoom popup so it doesn't linger over the next
     * dialog (mirrors the map-chooser's exit cleanup). */
    mapPreviewPopupClose();
    mapPreviewViewDestroy(previewView);

    /* Destroy refresh icon texture */
    if (s_refreshIcon) { SDL_DestroyTexture(s_refreshIcon); s_refreshIcon = nullptr; }
    s_refreshIconAttempted = false;
    if (s_lockIcon) { SDL_DestroyTexture(s_lockIcon); s_lockIcon = nullptr; }
    s_lockIconAttempted = false;
    if (s_voiceIcon) { SDL_DestroyTexture(s_voiceIcon); s_voiceIcon = nullptr; }
    if (s_voiceMutedIcon) { SDL_DestroyTexture(s_voiceMutedIcon); s_voiceMutedIcon = nullptr; }
    s_voiceIconsAttempted = false;

    /* Tear down ImGui */
    dialogDismissKeyboard(window);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    /* Restore logical presentation */
    dialogRestoreLogicalPresentation(renderer, savedLogW, savedLogH, savedLogMode);

#if !BOLO_MOBILE
    SDL_SetWindowResizable(window, true);
#endif

    /* Flush any quit events so the main loop doesn't exit immediately */
    SDL_FlushEvent(SDL_EVENT_QUIT);

    return result;
}
