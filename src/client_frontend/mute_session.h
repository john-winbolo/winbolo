/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * mute_session.h - the saved mute list (mute_list.h) as this client uses it:
 * where it is stored, and how it is applied to the players of a game.
 *
 * Storage. Desktop and mobile keep MuteList.json in the folder WinBolo.json
 * is in. The web build has a memory-only filesystem, so it keeps the same
 * JSON in the browser's localStorage under "wbMuteList". The list is local:
 * it is never part of the preferences WinBolo.net stores.
 *
 * A file that is not a list this code can read loads as an empty list and is
 * left where it is until the player changes the list; the first save after
 * that moves it aside to MuteList.json.bad (localStorage "wbMuteList.bad")
 * before writing the new one, so a list that will not load is never lost to
 * an unrelated save.
 *
 * Applying. muteSessionSync is called once a frame with the player slots as
 * the GUI shows them. Whenever a slot's player changes - someone joins, a
 * name changes, or the WinBolo.net verified flag arrives after the join - and
 * whenever the list itself changes, it sets that slot's three mutes from the
 * list:
 *   chat   clientSimSetChatMuted, client only
 *   voice  voiceSetPlayerMuted here and CMD_PLAYER_MUTE to the server
 *   pings  clientSimSetPingMuted here and CMD_PLAYER_PING_MUTE to the server
 * so a saved mute is in force from the moment the player appears and comes
 * back with them when they leave and rejoin. Spectators get the chat mute.
 * Bots and this client's own slot are never matched. A mute the list has no
 * room for (it is full) can be set on a slot for the game in progress alone,
 * with muteSessionSetSlotGameMute.
 *
 * It also keeps the players seen this session, newest first, for the
 * "Recently played with" list in Settings. That list is memory only.
 */

#ifndef MUTE_SESSION_H
#define MUTE_SESSION_H

#include <stdbool.h>
#include <stdint.h>

#include "mute_list.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;

/* One player slot as the GUI shows it. name may be NULL when !present. */
typedef struct {
    bool        present;
    const char *name;
    uint8_t     flags;      /* PLAYER_FLAG_* */
    const char *country;    /* ISO 3166-1 alpha-2, or "" / NULL */
} MuteSlotView;

/* Most players the recently-played list keeps. */
#define MUTE_RECENT_MAX 50

typedef struct {
    char    name[MUTE_NAME_MAX];
    bool    verified;
    char    country[3];
    int64_t lastSeen;           /* seconds since 1970, UTC */
    char    mapName[64];
} MuteRecentPlayer;

/* The saved list, read from storage on the first call. Change it through the
 * functions below, or change it directly and call muteSessionCommit. */
MuteList *muteSessionList(void);

/* Write the list to storage after a change. False when it could not be
 * written; the list in memory keeps the change either way. */
bool muteSessionCommit(void);

/* Set the three mutes for a player and save. verified picks the entry kind:
 * a WinBolo.net account entry for a verified player, a name entry for any
 * other. An entry left with all three off is removed. False when it could
 * not be stored (the list is full, or the name is empty or too long). */
bool muteSessionSetPlayer(const char *name, bool verified,
                          bool chat, bool voice, bool pings);

/* The entry that applies to a slot with this name and these PLAYER_FLAG_*
 * bits, or NULL. NULL for a bot. */
const MuteEntry *muteSessionMatch(const char *name, uint8_t flags);

/* True when the stored list could not be read in full when it was loaded,
 * and has not been saved since. */
bool muteSessionLoadHadProblem(void);

/* Apply the list to the players of a game. slots has MAX_TANKS entries. */
void muteSessionSync(struct ClientSim *cs, const MuteSlotView *slots,
                     int slotCount);

/* Forget which players the mutes were last applied to, so the next
 * muteSessionSync applies every slot again and tells the server again. The
 * frontend calls it whenever the active ClientSim changes: a new sim can be
 * allocated at the address of the one just freed, so muteSessionSync cannot
 * tell a new connection from the old one by the pointer alone. */
void muteSessionReset(void);

/* The three parts of a player that can be muted, as bits. */
#define MUTE_PART_CHAT  0x1u
#define MUTE_PART_VOICE 0x2u
#define MUTE_PART_PINGS 0x4u
#define MUTE_PART_ALL   (MUTE_PART_CHAT | MUTE_PART_VOICE | MUTE_PART_PINGS)

/* The MUTE_PART_* bits the saved list holds for the player in `slot`, as of
 * the last muteSessionSync. 0 for an empty slot, a bot and this client's own
 * slot. Kept per slot so a player row can ask every frame without a search
 * of the list. */
unsigned muteSessionSlotSaved(int slot);

/* Mute or unmute the named parts of the player in `slot` for this game only,
 * for a mute the saved list has no room for. Applied by the next
 * muteSessionSync, and dropped when the slot's player changes. */
void muteSessionSetSlotGameMute(int slot, unsigned parts, bool on);

/* The players seen this session, newest first. */
int muteSessionRecentCount(void);
const MuteRecentPlayer *muteSessionRecent(int index);

#ifdef __cplusplus
}
#endif

#endif /* MUTE_SESSION_H */
