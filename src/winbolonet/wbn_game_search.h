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
 * Name:          wbn_game_search.h
 * Purpose:       The conditions of a WinBolo.net game search
 *                (GET /api/v1/games/search), the query string
 *                they make, the website address they share
 *                with it, and the answer: a page of games, or
 *                the error the server gave.
 *
 *                Plain C with no ImGui and no transport, so
 *                test_wbn_game_search.c drives the same code the
 *                Game Logs dialog runs. The request itself is
 *                wbn_api_get_public_cancellable in http.h.
 *********************************************************/

#ifndef WBN_GAME_SEARCH_H
#define WBN_GAME_SEARCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct cJSON;

/* The website's Find a game page. It takes the same parameters as the API,
 * so a search here is a link there and the other way round. */
#define WBN_GS_WEBSITE_SEARCH "https://www.winbolo.net/games/search"

/* What the server allows (docs/game-search-api.md in the website's
 * repository). */
#define WBN_GS_MAX_CONDITIONS   8    /* conditions in one search */
#define WBN_GS_MAX_NAMES        6    /* names in one player list */
#define WBN_GS_MAX_TYPES_NOT    3    /* types in type_not */
#define WBN_GS_MAP_MAX_CHARS    36   /* map and map_like */
#define WBN_GS_MAP_LIKE_MIN     2    /* map_like */
#define WBN_GS_COUNT_LIMIT      64   /* count* and accounts* */
#define WBN_GS_LENGTH_LIMIT     6000 /* length_min, length_max, minutes */
#define WBN_GS_RATING_LOW       1    /* rating_min */
#define WBN_GS_RATING_HIGH      10
#define WBN_GS_MAX_RESULTS      500  /* matches a search pages through */
#define WBN_GS_MAX_LIMIT        100  /* games on one page */

/* The longest "in the last N days" the dialog offers. */
#define WBN_GS_LAST_DAYS_LIMIT  365

/* Room for the longest query string the conditions can make, with its NUL.
 * A search has at most 8 conditions. The longest are the three player
 * lists as name[]= entries: 18 names of 63 bytes, each byte three
 * characters once encoded, about 3,700 characters. The two map conditions
 * add about 400 and the rest under 200. */
#define WBN_GS_QUERY_MAX        8192

#define WBN_GS_TEXT_LEN  64   /* a map name or map text, with its NUL */
#define WBN_GS_NAME_LEN  64   /* a player name, with its NUL */

/* One per API parameter that is a condition, in the order the API lists
 * them. A condition in the dialog is one of these: a field and one of its
 * comparisons. */
typedef enum {
    WBN_GS_MAP = 0,       /* map: exactly this map (name or md5) */
    WBN_GS_MAP_LIKE,      /* map_like: the name contains the text */
    WBN_GS_PLAYERS,       /* players: all of them played */
    WBN_GS_PLAYERS_ANY,   /* players_any: at least one played */
    WBN_GS_PLAYERS_NOT,   /* players_not: none of them played */
    WBN_GS_COUNT,         /* count: exactly this many players, with or
                             without an account (computer tanks aside) */
    WBN_GS_COUNT_MIN,     /* count_min */
    WBN_GS_COUNT_MAX,     /* count_max */
    WBN_GS_ACCOUNTS,      /* accounts: exactly this many players with an
                             account */
    WBN_GS_ACCOUNTS_MIN,  /* accounts_min */
    WBN_GS_ACCOUNTS_MAX,  /* accounts_max */
    WBN_GS_DATE,          /* date: ended on this day (UTC) */
    WBN_GS_DATE_FROM,     /* date_from: on or after */
    WBN_GS_DATE_TO,       /* date_to: on or before */
    WBN_GS_TYPE,          /* type: of this type */
    WBN_GS_TYPE_NOT,      /* type_not: of none of these types */
    WBN_GS_REPLAY,        /* replay: yes or no */
    WBN_GS_LENGTH_MIN,    /* length_min: at least this many minutes */
    WBN_GS_LENGTH_MAX,    /* length_max: at most */
    WBN_GS_RATING_MIN,    /* rating_min: rated at least this */
    WBN_GS_PARAM_COUNT
} wbnGsParam;

/* The fields the dialog offers, each with the parameters that are its
 * comparisons. */
typedef enum {
    WBN_GS_FIELD_MAP = 0,
    WBN_GS_FIELD_PLAYERS,
    WBN_GS_FIELD_COUNT,       /* everyone who played */
    WBN_GS_FIELD_ACCOUNTS,    /* players with an account */
    WBN_GS_FIELD_DATE,
    WBN_GS_FIELD_TYPE,
    WBN_GS_FIELD_REPLAY,
    WBN_GS_FIELD_LENGTH,
    WBN_GS_FIELD_RATING,
    WBN_GS_FIELD_COUNT_OF
} wbnGsField;

/* Game types, as bits of WbnGsSlot.types. */
#define WBN_GS_TYPE_OPEN        0x1u
#define WBN_GS_TYPE_TOURNAMENT  0x2u
#define WBN_GS_TYPE_STRICT      0x4u
#define WBN_GS_TYPE_SCRIPTED    0x8u
#define WBN_GS_TYPE_ALL         0xFu

/* The orders, as the API names them. */
typedef enum {
    WBN_GS_SORT_NEWEST = 0,
    WBN_GS_SORT_OLDEST,
    WBN_GS_SORT_LONGEST,
    WBN_GS_SORT_RATED,
    WBN_GS_SORT_COUNT
} wbnGsSort;

/* One condition. Which members count depends on the parameter: text for
 * the map ones, names for the player lists, year/month/day for the dates,
 * types for the game type ones and number for the rest (replay: 1 yes,
 * 0 no). */
typedef struct {
    bool     set;
    int      seq;                       /* order the conditions were added */
    char     text[WBN_GS_TEXT_LEN];
    char     names[WBN_GS_MAX_NAMES][WBN_GS_NAME_LEN];
    int      numNames;
    int      number;
    int      year, month, day;
    int      lastDays;                  /* date_from only: 0 a fixed date,
                                           else the last this many days of 24
                                           hours, counted back from now */
    unsigned types;
} WbnGsSlot;

typedef struct {
    WbnGsSlot slot[WBN_GS_PARAM_COUNT];
    int       nextSeq;
} WbnGsConditions;

/* ---- Conditions ---- */

void wbnGsInit(WbnGsConditions *c);
/* How many conditions are set. */
int  wbnGsCount(const WbnGsConditions *c);
/* Marks p as set, as the newest condition (an existing one moves to the
 * end). The caller has filled in its value. */
void wbnGsMarkSet(WbnGsConditions *c, wbnGsParam p);
void wbnGsRemove(WbnGsConditions *c, wbnGsParam p);
/* The condition added last, or -1 when there is none. */
int  wbnGsLastAdded(const WbnGsConditions *c);
/* The set conditions in the order they were added. Returns how many. */
int  wbnGsOrdered(const WbnGsConditions *c, wbnGsParam out[WBN_GS_PARAM_COUNT]);
/* Whether two searches ask for the same games (order of adding aside). */
bool wbnGsSame(const WbnGsConditions *a, const WbnGsConditions *b);

/* Adds a name to a player list: false when the list is full, the name is
 * empty or too long, or the list already has it (letter case aside). */
bool wbnGsAddName(WbnGsSlot *s, const char *name);
void wbnGsRemoveName(WbnGsSlot *s, int index);

const char *wbnGsParamName(wbnGsParam p);
wbnGsField  wbnGsParamField(wbnGsParam p);
bool        wbnGsParamIsList(wbnGsParam p);
/* The parameters of a field: returns how many (up to 3). */
int         wbnGsFieldParams(wbnGsField f, wbnGsParam out[3]);
/* Whether any of a field's parameters is set. */
bool        wbnGsFieldInUse(const WbnGsConditions *c, wbnGsField f);

/* "open", "tournament", "strict" or "scripted" for one type bit, else NULL. */
const char *wbnGsTypeKey(unsigned typeBit);
/* The bit for a type key (case aside), or 0. */
unsigned    wbnGsTypeFromKey(const char *key);
const char *wbnGsSortName(wbnGsSort s);
/* The order an API sort name means; newest for anything else. */
wbnGsSort   wbnGsSortFromName(const char *name);

/* Whether a slot's value is one the server takes for that parameter. */
bool wbnGsSlotValid(wbnGsParam p, const WbnGsSlot *s);

/* ---- The last N days ---- */

/* Writes the day a date_from slot with lastDays set starts on, as of now.
 * The server compares whole UTC days, so that day reaches back a little
 * further than lastDays * 24 hours; wbnGsKeepEndedAfter drops the extra
 * games. Nothing changes in a slot with a fixed date. */
void wbnGsSlotResolveLastDays(WbnGsSlot *s, int64_t now);
/* The earliest end time a search's date_from takes when it counts back
 * from now, or 0 when it does not. */
int64_t wbnGsEndedAfter(const WbnGsConditions *c, int64_t now);

/* ---- The Interesting preset ---- */

/* Replaces c with: tournament or strict tournament (type takes one type,
 * so this is type_not open and scripted), at least 2 players, and ended in
 * the last 24 hours. */
void wbnGsPresetInteresting(WbnGsConditions *c, int64_t now);
/* Whether c is that search and nothing more. */
bool wbnGsIsInteresting(const WbnGsConditions *c);

/* ---- Query strings and addresses ---- */

/* Appends value to out percent-encoded (all but letters, digits and
 * "-._~"). Returns false when out is too small (out is then cut short). */
bool wbnGsEncodeAppend(char *out, size_t outLen, const char *value);

/* The query string (no leading '?') of a search. For the API every set
 * condition, sort, page and limit; for the website the conditions and the
 * sort when it is not newest, as the website writes its own address.
 * A list goes comma-separated, or as name[]= entries when one of its names
 * holds a comma. Returns false when out is too small. */
bool wbnGsBuildQuery(const WbnGsConditions *c, wbnGsSort sort, int page,
                     int limit, bool forWebsite, char *out, size_t outLen);
/* "games/search?<query>", the path wbn_api_get_* takes. */
bool wbnGsSearchPath(const WbnGsConditions *c, wbnGsSort sort, int page,
                     int limit, char *out, size_t outLen);
/* The website's address of a search. */
bool wbnGsWebsiteUrl(const WbnGsConditions *c, wbnGsSort sort,
                     char *out, size_t outLen);

/* Reads a search address (the website's or the API's, a bare query
 * string, with or without '?') into c and *sortOut, replacing what c held.
 * Parameters that are not conditions (page, limit) are passed over; a
 * condition whose value the server would refuse, a parameter the search
 * does not have, and conditions past WBN_GS_MAX_CONDITIONS are counted in
 * *skippedOut. Returns how many conditions were read; c is left as it was
 * when that is 0 and nothing else was read. */
int  wbnGsParseQuery(const char *address, WbnGsConditions *c,
                     wbnGsSort *sortOut, int *skippedOut);

/* The value part of a condition's chip ("Harbour Nine", "Moss, Quill",
 * "5", "2026-11-14", "30"), for the conditions whose value is not a word
 * to translate. Returns false for type, type_not and replay, which the
 * dialog writes from its own strings. */
bool wbnGsChipValue(const WbnGsConditions *c, wbnGsParam p,
                    char *out, size_t outLen);

/* ---- Dates (UTC) ---- */

int  wbnGsDaysInMonth(int year, int month);
bool wbnGsDateValid(int year, int month, int day);
/* Moves a date by days (negative is back). */
void wbnGsDateAddDays(int *year, int *month, int *day, int days);
/* Steps one part of a date: unit 0 the year, 1 the month, 2 the day.
 * Years and months keep the day inside the month they land on; months
 * and days carry into the next part. */
void wbnGsDateStep(int *year, int *month, int *day, int unit, int delta);
/* The UTC day of a unix time. */
void wbnGsDateFromUnix(int64_t unixSeconds, int *year, int *month, int *day);
/* The UTC parts of a unix time. */
void wbnGsUtcParts(int64_t unixSeconds, int *year, int *month, int *day,
                   int *hour, int *minute);

/* How long ago something was, in the largest unit that gives at least 1. */
typedef enum {
    WBN_GS_AGO_NOW = 0,   /* under a minute, or ahead of this clock */
    WBN_GS_AGO_MINUTES,
    WBN_GS_AGO_HOURS,
    WBN_GS_AGO_DAYS,
    WBN_GS_AGO_MONTHS,    /* of 30 days */
    WBN_GS_AGO_YEARS      /* of 365 days */
} wbnGsAgoUnit;
/* Rounds down. count gets the number of units, 0 for WBN_GS_AGO_NOW. */
wbnGsAgoUnit wbnGsAgo(int64_t unixSeconds, int64_t now, int *count);

/* ---- Layout ---- */

/* Whether the dialog has room for the list and the game side by side:
 * at least 50 em wide and 28 em tall. */
bool wbnGsWideLayout(float widthEm, float heightEm);

/* ---- The answer ---- */

#define WBN_GE_MAX_NAMES  64
#define WBN_GE_NAME_LEN   48

/* A game from games/search, or a log from logs/... (the same fields; the
 * ones games/search adds are left at "unknown" for a log). */
typedef struct {
    char    key[33];
    char    map[64];
    char    gameType[32];
    char    version[16];
    char    players[WBN_GE_MAX_NAMES][WBN_GE_NAME_LEN];
    int     numNames;
    int     numPlayers;            /* most tanks at once, computer tanks
                                      included; not what count compares */
    int64_t startTime;
    int64_t endTime;
    int     gameLengthSeconds;
    int     playLengthSeconds;     /* -1 when not known */
    bool    logAvailable;
    int64_t logSize;
    char    logSizeFormatted[16];
    float   rating;
    int     numRatings;
    int     numDownloads;
    int     mapId;                 /* 0 when none */
    char    mapMd5[33];
    char    gameTypeKey[16];
    int     totalPlayers;          /* everyone who played, with or without
                                      an account: what count compares;
                                      -1 when not given (a log) */
    int     accountPlayers;        /* what accounts compares; -1 when not
                                      given */
    int     guests;                /* players without an account, never
                                      below 0; -1 when not given */
    char    matched[WBN_GS_MAX_NAMES * 2][WBN_GE_NAME_LEN];
    int     numMatched;
    int     lengthSeconds;         /* -1 when not known */
    char    lengthKind[8];         /* "play", "server" or "" */
    char    lengthDisplay[24];
    char    downloadPath[96];
} WbnGameEntry;

/* Reads one game or log object. Fields it lacks keep their "unknown"
 * values, and a number outside what the field can hold is moved to the
 * nearest value it can. guests is read as given, 0 when it is below 0, and worked out as
 * totalPlayers less accountPlayers when only those two are given. */
void wbnGameEntryParse(const struct cJSON *obj, WbnGameEntry *e);
/* Whether name is one of the players the search matched (letter case
 * aside). */
bool wbnGameEntryMatched(const WbnGameEntry *e, const char *name);

typedef enum {
    WBN_GS_RESULT_OK = 0,
    WBN_GS_RESULT_BAD_REQUEST,   /* 400: errors[] says which parameters */
    WBN_GS_RESULT_RATE_LIMITED,  /* 429: wait retryAfter seconds */
    WBN_GS_RESULT_UNAVAILABLE,   /* 503: try again later */
    WBN_GS_RESULT_HTTP_ERROR,    /* any other status */
    WBN_GS_RESULT_NETWORK,       /* no answer */
    WBN_GS_RESULT_CANCELLED,
    WBN_GS_RESULT_PARSE_ERROR    /* 200 that is not a page of games */
} wbnGsResultKind;

#define WBN_GS_MAX_ERRORS    10
#define WBN_GS_MAX_WARNINGS  4
#define WBN_GS_MSG_LEN       256

typedef struct {
    char parameter[24];          /* "" when the problem is the whole search */
    char message[WBN_GS_MSG_LEN];
} WbnGsParamError;

typedef struct {
    wbnGsResultKind kind;
    int             httpStatus;
    WbnGameEntry   *games;       /* heap; wbnGsResultFree */
    int             numGames;
    int             total;
    int             totalPages;
    int             page;
    int             limit;
    int             maxResults;
    bool            hasNext;
    bool            totalCapped;
    char            sort[16];
    char            error[WBN_GS_MSG_LEN];
    WbnGsParamError errors[WBN_GS_MAX_ERRORS];
    int             numErrors;
    char            warnings[WBN_GS_MAX_WARNINGS][WBN_GS_MSG_LEN];
    int             numWarnings;
    int             retryAfter;  /* seconds; for 429 and 503, else 0 */
} WbnGsResult;

/* Reads an answer: httpStatus as the request returned it (-1 no answer,
 * -2 cancelled), body (may be NULL) and the Retry-After seconds (< 0 when
 * there was none). A page is read from "games", or from "logs" for the
 * logs/... lists, which page the same way. Games whose key is not 32 hex
 * digits are left out, and so are games past the first
 * WBN_GS_MAX_LIMIT, the most the server puts on a page. The paging numbers
 * are kept inside their ranges: page is at least 1 and no count is below
 * 0. */
void wbnGsParseResponse(int httpStatus, const char *body, int retryAfter,
                        WbnGsResult *out);
void wbnGsResultFree(WbnGsResult *r);

/* Drops the games of a page that ended before endedAfter (0 drops none)
 * and corrects the totals where the page shows what they are: when it is
 * the only page, or when the newest come first, so that the first game
 * dropped ends the list. On other pages the server's totals stay, which
 * can be a few games too many. */
void wbnGsKeepEndedAfter(WbnGsResult *r, int64_t endedAfter);

/* ---- Sorting the games on a page ---- */

/* The columns of the list. The server orders a search by none of players,
 * map or shortest, so these order only the games that are loaded. */
typedef enum {
    WBN_GS_COL_NONE = 0,     /* as the server sent them */
    WBN_GS_COL_MAP,
    WBN_GS_COL_PLAYERS,
    WBN_GS_COL_LENGTH,
    WBN_GS_COL_ENDED,
    WBN_GS_COL_COUNT
} wbnGsColumn;

/* When the game ended, or started when the end is not known. */
int64_t wbnGameEntryTime(const WbnGameEntry *e);
/* How many played: everyone, or the most tanks at once for a log that does
 * not say. */
int wbnGameEntryPlayers(const WbnGameEntry *e);
/* The length in seconds, or -1 when not known. */
int wbnGameEntryLength(const WbnGameEntry *e);
/* Below 0 when a goes before b, above 0 when after, 0 when the column does
 * not tell them apart. A game whose value is not known goes last in both
 * directions. */
int wbnGsCompareGames(const WbnGameEntry *a, const WbnGameEntry *b,
                      wbnGsColumn col, bool descending);
/* Pressing a column's heading: its first direction (A to Z for the map,
 * most first for the others), then the other one, then the server's order
 * again. */
void wbnGsColumnPressed(wbnGsColumn pressed, wbnGsColumn *col, bool *descending);

#ifdef __cplusplus
}
#endif

#endif /* WBN_GAME_SEARCH_H */
