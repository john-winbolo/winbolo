/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * mute_session.c - stores the saved mute list and applies it to the players
 * of a game. See mute_session.h.
 */

#include "mute_session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "client_sim.h"
#include "client_net.h"
#include "player_flags.h"
#include "playername_validate.h"
#include "../common/wb_log.h"
#if defined(WINBOLO_VOICE)
#include "voice.h"
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

static MuteList s_list;
static bool     s_loaded = false;
/* The stored copy could not be read in full: move it aside before the next
 * save writes over it. */
static bool     s_keepBadCopy = false;

static MuteRecentPlayer s_recent[MUTE_RECENT_MAX];
static int              s_recentCount = 0;

static int64_t muteNow(void) {
    return (int64_t)time(NULL);
}

/* ------------------------------------------------------------------ */
/* Storage                                                             */
/* ------------------------------------------------------------------ */

#ifdef __EMSCRIPTEN__

/* The web build's filesystem is memory only, so the list lives in the
 * browser's localStorage, as the guest name does (shell.html). */
EM_JS(char *, muteStoreReadJs, (const char *key), {
    try {
        var v = window.localStorage.getItem(UTF8ToString(key));
        if (v === null) return 0;
        var n = lengthBytesUTF8(v) + 1;
        var p = _malloc(n);
        if (p) stringToUTF8(v, p, n);
        return p;
    } catch (e) {
        return 0;
    }
});

EM_JS(int, muteStoreWriteJs, (const char *key, const char *value), {
    try {
        window.localStorage.setItem(UTF8ToString(key), UTF8ToString(value));
        return 1;
    } catch (e) {
        return 0;
    }
});

#define MUTE_STORE_KEY     "wbMuteList"
#define MUTE_STORE_BAD_KEY "wbMuteList.bad"

static MuteLoadResult muteStoreLoad(MuteList *list) {
    char *text = muteStoreReadJs(MUTE_STORE_KEY);
    if (!text) {
        muteListClear(list);
        return MUTE_LOAD_MISSING;
    }
    MuteLoadResult r = muteListFromJson(list, text);
    free(text);
    return r;
}

static void muteStoreKeepBadCopy(void) {
    char *text = muteStoreReadJs(MUTE_STORE_KEY);
    if (text) {
        muteStoreWriteJs(MUTE_STORE_BAD_KEY, text);
        free(text);
    }
}

static bool muteStoreSave(const MuteList *list) {
    char *text = muteListToJson(list);
    if (!text) return false;
    bool ok = muteStoreWriteJs(MUTE_STORE_KEY, text) != 0;
    free(text);
    return ok;
}

#else

/* MuteList.json in the folder WinBolo.json is in (gamefront.c's
 * getPreferenceFilePath), with the same fallback to the working folder. */
static const char *muteStorePath(void) {
    static char path[FILENAME_MAX];
    if (path[0] == '\0') {
        char *dir = SDL_GetPrefPath("WinBolo", "WinBolo");
        if (dir) {
            snprintf(path, sizeof(path), "%sMuteList.json", dir);
            SDL_free(dir);
        } else {
            snprintf(path, sizeof(path), "%s", "MuteList.json");
        }
    }
    return path;
}

static MuteLoadResult muteStoreLoad(MuteList *list) {
    return muteListLoadFile(list, muteStorePath());
}

/* Moves the stored file to MuteList.json.bad, replacing an older one. */
static void muteStoreKeepBadCopy(void) {
    char bad[FILENAME_MAX + 8];
    snprintf(bad, sizeof(bad), "%s.bad", muteStorePath());
    remove(bad);   /* rename will not replace a file on Windows */
    if (rename(muteStorePath(), bad) != 0) {
        WB_LOG_WARN(WB_LOG_CAT_CLIENT,
                    "mute list: could not keep the unreadable %s as %s",
                    muteStorePath(), bad);
    }
}

static bool muteStoreSave(const MuteList *list) {
    return muteListSaveFile(list, muteStorePath());
}

#endif

MuteList *muteSessionList(void) {
    if (!s_loaded) {
        s_loaded = true;
        muteListInit(&s_list);
        MuteLoadResult r = muteStoreLoad(&s_list);
        if (r == MUTE_LOAD_CORRUPT || r == MUTE_LOAD_PARTIAL) {
            s_keepBadCopy = true;
            WB_LOG_WARN(WB_LOG_CAT_CLIENT,
                        "mute list: stored list could not be read in full "
                        "(%d entries kept); it is kept as .bad on the next "
                        "change", s_list.count);
        }
    }
    return &s_list;
}

bool muteSessionLoadHadProblem(void) {
    muteSessionList();
    return s_keepBadCopy;
}

bool muteSessionCommit(void) {
    MuteList *list = muteSessionList();
    if (s_keepBadCopy) {
        muteStoreKeepBadCopy();
        s_keepBadCopy = false;
    }
    bool ok = muteStoreSave(list);
    if (!ok) {
        WB_LOG_WARN(WB_LOG_CAT_CLIENT, "mute list: save failed");
    }
    return ok;
}

bool muteSessionSetPlayer(const char *name, bool verified,
                          bool chat, bool voice, bool pings) {
    MuteList *list = muteSessionList();
    unsigned before = list->version;
    if (!muteListSet(list, verified ? MUTE_KIND_WBN : MUTE_KIND_NAME, name,
                     chat, voice, pings, muteNow(), true)) {
        return false;
    }
    if (list->version != before) muteSessionCommit();
    return true;
}

const MuteEntry *muteSessionMatch(const char *name, uint8_t flags) {
    if (!name || name[0] == '\0' || (flags & PLAYER_FLAG_BOT)) return NULL;
    return muteListMatch(muteSessionList(), name,
                         (flags & PLAYER_FLAG_WBN_VERIFIED) != 0);
}

/* ------------------------------------------------------------------ */
/* Recently played with                                                */
/* ------------------------------------------------------------------ */

static void muteRecentNote(const char *name, bool verified,
                           const char *country, const char *mapName) {
    int found = -1;
    for (int i = 0; i < s_recentCount; i++) {
        if (s_recent[i].verified == verified &&
            playerNameCompare(s_recent[i].name, name) == 0) {
            found = i;
            break;
        }
    }
    MuteRecentPlayer p;
    memset(&p, 0, sizeof(p));
    snprintf(p.name, sizeof(p.name), "%s", name);
    p.verified = verified;
    if (country && country[0] && country[1]) {
        p.country[0] = country[0];
        p.country[1] = country[1];
    }
    p.lastSeen = muteNow();
    snprintf(p.mapName, sizeof(p.mapName), "%s", mapName ? mapName : "");
    /* Newest first: everything in front of the old place moves down one,
     * or, for a new player, everything moves and the oldest falls off. */
    int from = found >= 0 ? found
             : (s_recentCount < MUTE_RECENT_MAX ? s_recentCount++
                                                : MUTE_RECENT_MAX - 1);
    memmove(&s_recent[1], &s_recent[0], (size_t)from * sizeof(s_recent[0]));
    s_recent[0] = p;
}

int muteSessionRecentCount(void) {
    return s_recentCount;
}

const MuteRecentPlayer *muteSessionRecent(int index) {
    if (index < 0 || index >= s_recentCount) return NULL;
    return &s_recent[index];
}

/* ------------------------------------------------------------------ */
/* Applying the list to a game                                         */
/* ------------------------------------------------------------------ */

/* Who a slot held when its mutes were last set. */
typedef struct {
    bool valid;
    bool verified;
    char name[MUTE_NAME_MAX];
} MuteSlotKey;

#define MUTE_SPECTATOR_SLOTS 32

static struct ClientSim *s_syncCs = NULL;
static unsigned          s_syncVersion = 0;
static int               s_syncNetStatus = -1;
static MuteSlotKey       s_slotKey[MAX_TANKS];
static MuteSlotKey       s_specKey[MUTE_SPECTATOR_SLOTS];
/* The MUTE_PART_* bits the saved list holds for each slot's player, as of
 * the last time the slot was applied, so the player rows can ask every frame
 * without searching the list. */
static unsigned          s_slotSaved[MAX_TANKS];
/* The MUTE_PART_* bits muted on each slot for this game only, because the
 * saved list had no room for them. Cleared when the slot's player changes. */
static unsigned          s_slotGame[MAX_TANKS];
/* A game-only mute changed since the last sync: apply the slots again. */
static bool              s_gameMuteChanged = false;

static void muteKeyMake(MuteSlotKey *k, bool valid, const char *name,
                        uint8_t flags) {
    memset(k, 0, sizeof(*k));
    if (!valid || !name || name[0] == '\0' || (flags & PLAYER_FLAG_BOT)) {
        return;
    }
    k->valid = true;
    k->verified = (flags & PLAYER_FLAG_WBN_VERIFIED) != 0;
    snprintf(k->name, sizeof(k->name), "%s", name);
}

static bool muteKeySame(const MuteSlotKey *a, const MuteSlotKey *b) {
    if (a->valid != b->valid) return false;
    if (!a->valid) return true;
    return a->verified == b->verified && strcmp(a->name, b->name) == 0;
}

/* Set one player slot's three mutes from the list. `announce` sends a mute
 * that is on to the server even when this client already holds it, for a
 * new player in the slot or a server that may have dropped what it had. */
static void muteApplySlot(struct ClientSim *cs, int slot,
                          const MuteSlotKey *k, bool announce) {
    const MuteEntry *e = k->valid
        ? muteListMatch(&s_list, k->name, k->verified) : NULL;
    const unsigned game = k->valid ? s_slotGame[slot] : 0u;
    const bool chat  = (e && e->chat) || (game & MUTE_PART_CHAT);
    const bool pings = (e && e->pings) || (game & MUTE_PART_PINGS);
    s_slotSaved[slot] = e ? ((e->chat ? MUTE_PART_CHAT : 0u) |
                             (e->voice ? MUTE_PART_VOICE : 0u) |
                             (e->pings ? MUTE_PART_PINGS : 0u))
                          : 0u;
    clientSimSetChatMuted(cs, (uint8_t)slot, chat);
    if (!k->valid) {
        /* Nobody there, a bot or this client: the voice and ping mutes of
         * whoever left were cleared with their departure (CTRL_PLAYER_LEAVE,
         * sdl3ImguiClearPlayer), and the server swept its own copies. */
        return;
    }
#if defined(WINBOLO_VOICE)
    {
        const bool voice = (e && e->voice) || (game & MUTE_PART_VOICE);
        const bool cur = voiceIsPlayerMuted(slot);
        if (voice != cur || (voice && announce)) {
            voiceSetPlayerMuted(slot, voice);
            clientSimNetSendPlayerMute(cs, (BYTE)slot, voice);
        }
    }
#endif
    {
        const bool cur = clientSimIsPingMuted(cs, (uint8_t)slot);
        if (pings != cur || (pings && announce)) {
            clientSimSetPingMuted(cs, (uint8_t)slot, pings);
            clientSimNetSendPlayerPingMute(cs, (BYTE)slot, pings);
        }
    }
}

void muteSessionReset(void) {
    s_syncCs = NULL;
    memset(s_slotKey, 0, sizeof(s_slotKey));
    memset(s_specKey, 0, sizeof(s_specKey));
    memset(s_slotSaved, 0, sizeof(s_slotSaved));
    memset(s_slotGame, 0, sizeof(s_slotGame));
    s_gameMuteChanged = false;
}

unsigned muteSessionSlotSaved(int slot) {
    if (slot < 0 || slot >= MAX_TANKS) return 0u;
    return s_slotSaved[slot];
}

void muteSessionSetSlotGameMute(int slot, unsigned parts, bool on) {
    if (slot < 0 || slot >= MAX_TANKS) return;
    const unsigned before = s_slotGame[slot];
    if (on) s_slotGame[slot] |= (parts & MUTE_PART_ALL);
    else    s_slotGame[slot] &= ~parts;
    if (s_slotGame[slot] != before) s_gameMuteChanged = true;
}

void muteSessionSync(struct ClientSim *cs, const MuteSlotView *slots,
                     int slotCount) {
    MuteList *list = muteSessionList();
    if (cs == NULL) {
        muteSessionReset();
        return;
    }
    bool resend = false;
    if (cs != s_syncCs) {
        /* A new connection: nothing this client set on the last one counts,
         * and the server it is talking to knows none of it. The pointer
         * alone does not say so - a sim freed at the end of one game and one
         * allocated for the next can have the same address - so the frontend
         * also calls muteSessionReset when the active sim changes. */
        muteSessionReset();
        s_syncCs = cs;
        s_syncNetStatus = -1;
        resend = true;
    }
    /* Lobby, countdown and game are phases of one connection, but tell the
     * server again on each change, so a mute is in force whatever the server
     * kept across the change. */
    const int net = (int)clientSimGetNetStatus(cs);
    if (net != s_syncNetStatus) {
        s_syncNetStatus = net;
        resend = true;
    }
    const bool listChanged = list->version != s_syncVersion ||
                             s_gameMuteChanged;
    s_syncVersion = list->version;
    s_gameMuteChanged = false;

    const bool spectator = clientSimIsSpectator(cs);
    const int  self = spectator ? -1 : (int)clientSimGetMyPlayerNum(cs);
    const char *mapName = clientSimGetMapName(cs);

    if (slotCount > MAX_TANKS) slotCount = MAX_TANKS;
    for (int i = 0; slots && i < slotCount; i++) {
        MuteSlotKey k;
        muteKeyMake(&k, slots[i].present && i != self, slots[i].name,
                    slots[i].flags);
        const bool keyChanged = !muteKeySame(&k, &s_slotKey[i]);
        if (!keyChanged && !listChanged && !resend) continue;
        /* A game-only mute was on the player who held the slot. */
        if (keyChanged) s_slotGame[i] = 0u;
        muteApplySlot(cs, i, &k, keyChanged || resend);
        if (keyChanged && k.valid) {
            muteRecentNote(k.name, k.verified, slots[i].country, mapName);
        }
        s_slotKey[i] = k;
    }

    /* Spectators can only chat, so only the chat mute applies to them. A
     * spectating client is in this roster too, under a number it is not
     * told, so its own entry is known by its name. */
    char ownName[MUTE_NAME_MAX];
    ownName[0] = '\0';
    if (spectator) clientSimGetPlayerName(cs, ownName, sizeof(ownName));
    for (int i = 0; i < MUTE_SPECTATOR_SLOTS; i++) {
        const ClientSpectatorSlot *sp =
            clientSimGetSpectatorSlot(cs, (uint8_t)i);
        if (!sp) break;
        const bool isOwn = ownName[0] != '\0' &&
                           strcmp(ownName, sp->playerName) == 0;
        MuteSlotKey k;
        muteKeyMake(&k, sp->connected && !isOwn, sp->playerName,
                    sp->clientFlags);
        const bool keyChanged = !muteKeySame(&k, &s_specKey[i]);
        if (!keyChanged && !listChanged) continue;
        const MuteEntry *e = k.valid
            ? muteListMatch(list, k.name, k.verified) : NULL;
        clientSimSetSpectatorChatMuted(cs, (uint8_t)i, e && e->chat);
        if (keyChanged && k.valid) {
            muteRecentNote(k.name, k.verified, sp->countryCode, mapName);
        }
        s_specKey[i] = k;
    }
}
