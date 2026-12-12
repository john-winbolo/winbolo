/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * report_link.h - the address of WinBolo.net's report form, with the player
 * and the game filled in.
 *
 * The form is https://www.winbolo.net/report and reads these query
 * parameters, every one a prefill the person reporting can change:
 *
 *   player    the reported player's name as the game showed it
 *   verified  1 when the game showed the WinBolo.net verified badge, else 0
 *   server    the game's WinBolo.net server key (32 hex digits, lowercase)
 *             when it has one, otherwise host:port; left out for a
 *             single-player game
 *   map       the map's name
 *   time      when Report was pressed, UTC, as 2026-12-10T14:32:05Z
 *   platform  windows, mac, linux, deck, ios, android or web
 *   version   this client's version
 *   reason    chat, voice, name, cheating or other
 *
 * The reporter's own name and any chat text are never part of it. Values
 * are percent-encoded as UTF-8, everything but RFC 3986's unreserved
 * characters. The whole address is kept to REPORT_LINK_MAX_LEN characters by
 * shortening the map name, at a character boundary, when it would be longer.
 *
 * Plain C with no display or network dependency, so every client build
 * compiles it and the unit tests run it directly.
 */

#ifndef REPORT_LINK_H
#define REPORT_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REPORT_LINK_BASE "https://www.winbolo.net/report"

/* Longest address reportLinkBuild makes, in characters, NUL not counted. */
#define REPORT_LINK_MAX_LEN 2000

/* Room for any address reportLinkBuild makes, NUL included. */
#define REPORT_LINK_BUF_SIZE (REPORT_LINK_MAX_LEN + 1)

/* Most characters of the version kept. */
#define REPORT_LINK_VERSION_MAX 40

/* Bytes for reportLinkFormatTime's text, NUL included. */
#define REPORT_LINK_TIME_SIZE 21

typedef enum {
    REPORT_REASON_NONE = 0,   /* no reason parameter */
    REPORT_REASON_CHAT,
    REPORT_REASON_VOICE,
    REPORT_REASON_NAME,
    REPORT_REASON_CHEATING,
    REPORT_REASON_OTHER
} ReportReason;

typedef struct {
    const char  *player;      /* UTF-8; NULL or "" leaves it empty */
    bool         verified;
    /* The WinBolo.net server key when the game has one. Used when it is 32
     * hex digits (lowercased); otherwise serverHostPort is. */
    const char  *serverKey;
    /* host:port, an IPv6 host in brackets. Used when there is no usable
     * key. Both empty or NULL: no server parameter (a single-player game). */
    const char  *serverHostPort;
    const char  *map;         /* UTF-8 */
    int64_t      when;        /* seconds since 1970, UTC */
    const char  *platform;    /* reportLinkPlatform's word */
    const char  *version;     /* cleaned by reportLinkCleanVersion */
    ReportReason reason;
} ReportLinkFields;

/*********************************************************
 *NAME:          reportLinkBuild
 *PURPOSE:
 *  Writes the report form's address for `f` into out (outSize bytes; a
 *  buffer of REPORT_LINK_BUF_SIZE always has room). Returns the length
 *  written, or 0 when out is too small to hold even the address with the
 *  map name left out (out is then "").
 *********************************************************/
size_t reportLinkBuild(const ReportLinkFields *f, char *out, size_t outSize);

/*********************************************************
 *NAME:          reportLinkFormatTime
 *PURPOSE:
 *  Writes `when` (seconds since 1970) as UTC ISO 8601,
 *  "2026-12-10T14:32:05Z", into out (REPORT_LINK_TIME_SIZE bytes).
 *********************************************************/
void reportLinkFormatTime(int64_t when, char out[REPORT_LINK_TIME_SIZE]);

/*********************************************************
 *NAME:          reportLinkCleanVersion
 *PURPOSE:
 *  Copies the characters of `in` the form accepts in a version - letters,
 *  digits, . - + _ ( ) and space - into out, at most
 *  REPORT_LINK_VERSION_MAX of them, dropping the rest. outSize must be
 *  REPORT_LINK_VERSION_MAX + 1 or more for the whole of it to fit.
 *********************************************************/
void reportLinkCleanVersion(const char *in, char *out, size_t outSize);

/*********************************************************
 *NAME:          reportLinkServerKeyValid
 *PURPOSE:
 *  True when `key` is 32 hex digits, in either case.
 *********************************************************/
bool reportLinkServerKeyValid(const char *key);

/*********************************************************
 *NAME:          reportLinkPlatform
 *PURPOSE:
 *  The platform word for this build: windows, mac, linux, ios, android or
 *  web, and deck for a Linux build running on a Steam Deck (steamDeck).
 *********************************************************/
const char *reportLinkPlatform(bool steamDeck);

/*********************************************************
 *NAME:          reportLinkReasonWord
 *PURPOSE:
 *  The form's word for a reason, or NULL for REPORT_REASON_NONE.
 *********************************************************/
const char *reportLinkReasonWord(ReportReason reason);

#ifdef __cplusplus
}
#endif

#endif /* REPORT_LINK_H */
