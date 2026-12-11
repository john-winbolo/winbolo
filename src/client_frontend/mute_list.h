/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * mute_list.h - the players this client has muted or blocked, kept between
 * sessions.
 *
 * One entry per player: whose it is, and which of their chat, voice and
 * smart pings are kept from reaching this client. Two kinds of entry, and a
 * slot is matched against only one of them:
 *
 *   MUTE_KIND_WBN   a WinBolo.net account name. Matches only a slot that
 *                   carries PLAYER_FLAG_WBN_VERIFIED, whose name is the
 *                   account name and cannot change.
 *   MUTE_KIND_NAME  a name as typed by an unverified player, a guest or a
 *                   LAN player. Matches only a slot WITHOUT that flag, so a
 *                   verified account is never caught by an entry made
 *                   against somebody else wearing its name.
 *
 * Names compare with playerNameCompare: NFC, then ASCII letters without
 * regard to case.
 *
 * The list is plain data with no display, sound or network dependency, so
 * every client build compiles it, the web and mobile included. Applying the
 * list to the players of a game is mute_session.c's job; storing it is the
 * caller's, through the text and file functions below.
 *
 * File format (MuteList.json, beside WinBolo.json):
 *
 *   { "version": 1,
 *     "entries": [ { "kind": "wbn", "name": "Marlowe_7",
 *                    "chat": true, "voice": true, "pings": false,
 *                    "addedAt": 1765400000 } ] }
 *
 * addedAt is seconds since 1970 (UTC). Members this version does not know are
 * ignored, so a later version can add fields (a WinBolo.net sync stamp, say)
 * and still be read here.
 */

#ifndef MUTE_LIST_H
#define MUTE_LIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Most entries a list holds. An add past it is refused, and a file holding
 * more is read up to it. */
#define MUTE_LIST_MAX 1000

/* Bytes in an entry's name, NUL included: the wire's player-name size
 * (PACKET_MAX_PLAYER_NAME), so any name a slot can carry fits. */
#define MUTE_NAME_MAX 64

/* The file format version this code writes. */
#define MUTE_LIST_FILE_VERSION 1

typedef enum {
    MUTE_KIND_WBN = 0,   /* WinBolo.net account name: verified slots only */
    MUTE_KIND_NAME = 1   /* name alone: slots without the verified flag only */
} MuteKind;

typedef struct {
    MuteKind kind;
    char     name[MUTE_NAME_MAX];
    bool     chat;     /* their chat lines are dropped here */
    bool     voice;    /* their voice is muted here and at the server */
    bool     pings;    /* their smart pings are hidden here and at the server */
    int64_t  addedAt;  /* seconds since 1970, UTC */
} MuteEntry;

typedef struct {
    MuteEntry *entries;
    int        count;
    int        cap;
    /* Goes up by one on every change, so a reader can tell that the list it
     * applied is no longer the list. Never reset by muteListClear. */
    unsigned   version;
} MuteList;

/* What a load found. */
typedef enum {
    MUTE_LOAD_OK = 0,       /* read, every entry taken */
    MUTE_LOAD_MISSING,      /* no file: an empty list */
    MUTE_LOAD_CORRUPT,      /* not JSON, not the expected shape, or unreadable:
                               an empty list */
    MUTE_LOAD_PARTIAL       /* read, but some entries were dropped as bad,
                               duplicate or past MUTE_LIST_MAX */
} MuteLoadResult;

void muteListInit(MuteList *list);
void muteListFree(MuteList *list);
void muteListClear(MuteList *list);

/* Index of the entry of this kind whose name compares equal, or -1. */
int muteListFind(const MuteList *list, MuteKind kind, const char *name);

/* The entry that applies to a slot showing `name`, verified or not, or NULL.
 * A verified slot is matched against MUTE_KIND_WBN entries only and an
 * unverified one against MUTE_KIND_NAME entries only. */
const MuteEntry *muteListMatch(const MuteList *list, const char *name,
                               bool verified);

/* Set the three switches on the entry for kind/name, adding it with addedAt
 * `now` when there is none. With all three off, the entry is removed if
 * removeWhenClear is true and kept (all off) otherwise.
 *
 * Returns false when nothing could be stored: an empty or over-long name, a
 * full list, or no memory. Setting an entry to what it already holds returns
 * true and does not count as a change. */
bool muteListSet(MuteList *list, MuteKind kind, const char *name,
                 bool chat, bool voice, bool pings, int64_t now,
                 bool removeWhenClear);

/* Remove the entry at `index`. False when there is no such entry. */
bool muteListRemove(MuteList *list, int index);

/* The list as JSON text, in the format above. The caller frees it with
 * free(). NULL on no memory. */
char *muteListToJson(const MuteList *list);

/* Replace the list with what `json` holds. The list is left empty and
 * MUTE_LOAD_CORRUPT returned when the text is not the expected shape. */
MuteLoadResult muteListFromJson(MuteList *list, const char *json);

/* Replace the list with what the file at `path` holds. */
MuteLoadResult muteListLoadFile(MuteList *list, const char *path);

/* Write the list to `path` through a temporary file and a rename, so a
 * crash mid-write leaves the old file whole. False when it could not be
 * written. */
bool muteListSaveFile(const MuteList *list, const char *path);

/* The kind's name in the file: "wbn" or "name". */
const char *muteKindName(MuteKind kind);

#ifdef __cplusplus
}
#endif

#endif /* MUTE_LIST_H */
