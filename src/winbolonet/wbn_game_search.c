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
 * Name:          wbn_game_search.c
 * Purpose:       The conditions, query string, website address
 *                and answer of a WinBolo.net game search. See
 *                wbn_game_search.h.
 *********************************************************/

#include "wbn_game_search.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

/* ---- Parameters ---- */

static const char *const s_paramNames[WBN_GS_PARAM_COUNT] = {
    "map", "map_like",
    "players", "players_any", "players_not",
    "count", "count_min", "count_max",
    "accounts", "accounts_min", "accounts_max",
    "date", "date_from", "date_to",
    "type", "type_not",
    "replay",
    "length_min", "length_max",
    "rating_min",
};

static const wbnGsField s_paramFields[WBN_GS_PARAM_COUNT] = {
    WBN_GS_FIELD_MAP, WBN_GS_FIELD_MAP,
    WBN_GS_FIELD_PLAYERS, WBN_GS_FIELD_PLAYERS, WBN_GS_FIELD_PLAYERS,
    WBN_GS_FIELD_COUNT, WBN_GS_FIELD_COUNT, WBN_GS_FIELD_COUNT,
    WBN_GS_FIELD_ACCOUNTS, WBN_GS_FIELD_ACCOUNTS, WBN_GS_FIELD_ACCOUNTS,
    WBN_GS_FIELD_DATE, WBN_GS_FIELD_DATE, WBN_GS_FIELD_DATE,
    WBN_GS_FIELD_TYPE, WBN_GS_FIELD_TYPE,
    WBN_GS_FIELD_REPLAY,
    WBN_GS_FIELD_LENGTH, WBN_GS_FIELD_LENGTH,
    WBN_GS_FIELD_RATING,
};

static const char *const s_sortNames[WBN_GS_SORT_COUNT] = {
    "newest", "oldest", "longest", "rated",
};

static const struct { unsigned bit; const char *key; } s_types[] = {
    { WBN_GS_TYPE_OPEN,       "open" },
    { WBN_GS_TYPE_TOURNAMENT, "tournament" },
    { WBN_GS_TYPE_STRICT,     "strict" },
    { WBN_GS_TYPE_SCRIPTED,   "scripted" },
};
#define NUM_TYPES ((int)(sizeof(s_types) / sizeof(s_types[0])))

const char *wbnGsParamName(wbnGsParam p) {
    if ((int)p < 0 || p >= WBN_GS_PARAM_COUNT) return "";
    return s_paramNames[p];
}

wbnGsField wbnGsParamField(wbnGsParam p) {
    if ((int)p < 0 || p >= WBN_GS_PARAM_COUNT) return WBN_GS_FIELD_MAP;
    return s_paramFields[p];
}

bool wbnGsParamIsList(wbnGsParam p) {
    return p == WBN_GS_PLAYERS || p == WBN_GS_PLAYERS_ANY ||
           p == WBN_GS_PLAYERS_NOT || p == WBN_GS_TYPE_NOT;
}

int wbnGsFieldParams(wbnGsField f, wbnGsParam out[3]) {
    int n = 0;
    for (int p = 0; p < WBN_GS_PARAM_COUNT && n < 3; p++) {
        if (s_paramFields[p] == f) out[n++] = (wbnGsParam)p;
    }
    return n;
}

bool wbnGsFieldInUse(const WbnGsConditions *c, wbnGsField f) {
    for (int p = 0; p < WBN_GS_PARAM_COUNT; p++) {
        if (s_paramFields[p] == f && c->slot[p].set) return true;
    }
    return false;
}

const char *wbnGsTypeKey(unsigned typeBit) {
    for (int i = 0; i < NUM_TYPES; i++) {
        if (s_types[i].bit == typeBit) return s_types[i].key;
    }
    return NULL;
}

unsigned wbnGsTypeFromKey(const char *key) {
    if (key == NULL) return 0;
    for (int i = 0; i < NUM_TYPES; i++) {
        if (SDL_strcasecmp(s_types[i].key, key) == 0) return s_types[i].bit;
    }
    return 0;
}

const char *wbnGsSortName(wbnGsSort s) {
    if ((int)s < 0 || s >= WBN_GS_SORT_COUNT) return s_sortNames[0];
    return s_sortNames[s];
}

wbnGsSort wbnGsSortFromName(const char *name) {
    if (name != NULL) {
        for (int i = 0; i < WBN_GS_SORT_COUNT; i++) {
            if (SDL_strcasecmp(s_sortNames[i], name) == 0) return (wbnGsSort)i;
        }
    }
    return WBN_GS_SORT_NEWEST;
}

/* ---- Conditions ---- */

void wbnGsInit(WbnGsConditions *c) {
    SDL_memset(c, 0, sizeof(*c));
    c->nextSeq = 1;
}

int wbnGsCount(const WbnGsConditions *c) {
    int n = 0;
    for (int p = 0; p < WBN_GS_PARAM_COUNT; p++) {
        if (c->slot[p].set) n++;
    }
    return n;
}

void wbnGsMarkSet(WbnGsConditions *c, wbnGsParam p) {
    if ((int)p < 0 || p >= WBN_GS_PARAM_COUNT) return;
    if (c->nextSeq < 1) c->nextSeq = 1;
    c->slot[p].set = true;
    c->slot[p].seq = c->nextSeq++;
}

void wbnGsRemove(WbnGsConditions *c, wbnGsParam p) {
    if ((int)p < 0 || p >= WBN_GS_PARAM_COUNT) return;
    SDL_memset(&c->slot[p], 0, sizeof(c->slot[p]));
}

int wbnGsLastAdded(const WbnGsConditions *c) {
    int best = -1;
    int bestSeq = 0;
    for (int p = 0; p < WBN_GS_PARAM_COUNT; p++) {
        if (c->slot[p].set && (best < 0 || c->slot[p].seq > bestSeq)) {
            best = p;
            bestSeq = c->slot[p].seq;
        }
    }
    return best;
}

int wbnGsOrdered(const WbnGsConditions *c, wbnGsParam out[WBN_GS_PARAM_COUNT]) {
    int n = 0;
    for (int p = 0; p < WBN_GS_PARAM_COUNT; p++) {
        if (c->slot[p].set) out[n++] = (wbnGsParam)p;
    }
    /* Insertion sort on seq: there are at most 20. */
    for (int i = 1; i < n; i++) {
        wbnGsParam v = out[i];
        int j = i - 1;
        while (j >= 0 && c->slot[out[j]].seq > c->slot[v].seq) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = v;
    }
    return n;
}

bool wbnGsSame(const WbnGsConditions *a, const WbnGsConditions *b) {
    char qa[WBN_GS_QUERY_MAX], qb[WBN_GS_QUERY_MAX];
    bool okA = wbnGsBuildQuery(a, WBN_GS_SORT_NEWEST, 1, 1, true, qa, sizeof(qa));
    bool okB = wbnGsBuildQuery(b, WBN_GS_SORT_NEWEST, 1, 1, true, qb, sizeof(qb));
    return okA && okB && strcmp(qa, qb) == 0;
}

bool wbnGsAddName(WbnGsSlot *s, const char *name) {
    if (name == NULL) return false;
    /* Spaces at either end are not part of a name. */
    while (*name == ' ') name++;
    size_t len = strlen(name);
    while (len > 0 && name[len - 1] == ' ') len--;
    if (len == 0 || len >= WBN_GS_NAME_LEN) return false;
    if (s->numNames >= WBN_GS_MAX_NAMES) return false;
    char clean[WBN_GS_NAME_LEN];
    SDL_memcpy(clean, name, len);
    clean[len] = '\0';
    for (int i = 0; i < s->numNames; i++) {
        if (SDL_strcasecmp(s->names[i], clean) == 0) return false;
    }
    SDL_strlcpy(s->names[s->numNames], clean, WBN_GS_NAME_LEN);
    s->numNames++;
    return true;
}

void wbnGsRemoveName(WbnGsSlot *s, int index) {
    if (index < 0 || index >= s->numNames) return;
    for (int i = index; i + 1 < s->numNames; i++) {
        SDL_strlcpy(s->names[i], s->names[i + 1], WBN_GS_NAME_LEN);
    }
    s->numNames--;
    s->names[s->numNames][0] = '\0';
}

static int typeBitCount(unsigned types) {
    int n = 0;
    for (int i = 0; i < NUM_TYPES; i++) {
        if (types & s_types[i].bit) n++;
    }
    return n;
}

bool wbnGsSlotValid(wbnGsParam p, const WbnGsSlot *s) {
    switch (p) {
    case WBN_GS_MAP: {
        size_t n = SDL_utf8strlen(s->text);
        return n >= 1 && n <= WBN_GS_MAP_MAX_CHARS;
    }
    case WBN_GS_MAP_LIKE: {
        size_t n = SDL_utf8strlen(s->text);
        return n >= WBN_GS_MAP_LIKE_MIN && n <= WBN_GS_MAP_MAX_CHARS;
    }
    case WBN_GS_PLAYERS:
    case WBN_GS_PLAYERS_ANY:
    case WBN_GS_PLAYERS_NOT:
        if (s->numNames < 1 || s->numNames > WBN_GS_MAX_NAMES) return false;
        for (int i = 0; i < s->numNames; i++) {
            if (s->names[i][0] == '\0') return false;
        }
        return true;
    case WBN_GS_COUNT:
    case WBN_GS_COUNT_MIN:
    case WBN_GS_COUNT_MAX:
    case WBN_GS_ACCOUNTS:
    case WBN_GS_ACCOUNTS_MIN:
    case WBN_GS_ACCOUNTS_MAX:
        return s->number >= 0 && s->number <= WBN_GS_COUNT_LIMIT;
    case WBN_GS_DATE_FROM:
        return s->lastDays >= 0 && s->lastDays <= WBN_GS_LAST_DAYS_LIMIT &&
               wbnGsDateValid(s->year, s->month, s->day);
    case WBN_GS_DATE:
    case WBN_GS_DATE_TO:
        return wbnGsDateValid(s->year, s->month, s->day);
    case WBN_GS_TYPE:
        return typeBitCount(s->types) == 1 && (s->types & ~WBN_GS_TYPE_ALL) == 0;
    case WBN_GS_TYPE_NOT: {
        int n = typeBitCount(s->types);
        return n >= 1 && n <= WBN_GS_MAX_TYPES_NOT && (s->types & ~WBN_GS_TYPE_ALL) == 0;
    }
    case WBN_GS_REPLAY:
        return s->number == 0 || s->number == 1;
    case WBN_GS_LENGTH_MIN:
    case WBN_GS_LENGTH_MAX:
        return s->number >= 0 && s->number <= WBN_GS_LENGTH_LIMIT;
    case WBN_GS_RATING_MIN:
        return s->number >= WBN_GS_RATING_LOW && s->number <= WBN_GS_RATING_HIGH;
    default:
        return false;
    }
}

/* ---- The last N days ---- */

void wbnGsSlotResolveLastDays(WbnGsSlot *s, int64_t now) {
    if (s->lastDays <= 0) return;
    wbnGsDateFromUnix(now - (int64_t)s->lastDays * 86400, &s->year, &s->month, &s->day);
}

int64_t wbnGsEndedAfter(const WbnGsConditions *c, int64_t now) {
    const WbnGsSlot *s = &c->slot[WBN_GS_DATE_FROM];
    if (!s->set || s->lastDays <= 0) return 0;
    return now - (int64_t)s->lastDays * 86400;
}

/* ---- The Interesting preset ---- */

#define INTERESTING_DAYS       1
#define INTERESTING_PLAYERS    2
#define INTERESTING_NOT_TYPES  (WBN_GS_TYPE_OPEN | WBN_GS_TYPE_SCRIPTED)

void wbnGsPresetInteresting(WbnGsConditions *c, int64_t now) {
    wbnGsInit(c);
    c->slot[WBN_GS_TYPE_NOT].types = INTERESTING_NOT_TYPES;
    wbnGsMarkSet(c, WBN_GS_TYPE_NOT);
    c->slot[WBN_GS_COUNT_MIN].number = INTERESTING_PLAYERS;
    wbnGsMarkSet(c, WBN_GS_COUNT_MIN);
    c->slot[WBN_GS_DATE_FROM].lastDays = INTERESTING_DAYS;
    wbnGsSlotResolveLastDays(&c->slot[WBN_GS_DATE_FROM], now);
    wbnGsMarkSet(c, WBN_GS_DATE_FROM);
}

bool wbnGsIsInteresting(const WbnGsConditions *c) {
    return wbnGsCount(c) == 3 &&
           c->slot[WBN_GS_TYPE_NOT].set &&
           c->slot[WBN_GS_TYPE_NOT].types == INTERESTING_NOT_TYPES &&
           c->slot[WBN_GS_COUNT_MIN].set &&
           c->slot[WBN_GS_COUNT_MIN].number == INTERESTING_PLAYERS &&
           c->slot[WBN_GS_DATE_FROM].set &&
           c->slot[WBN_GS_DATE_FROM].lastDays == INTERESTING_DAYS;
}

/* ---- Query strings ---- */

/* Appends text as it is. */
static bool appendRaw(char *out, size_t outLen, const char *text) {
    size_t have = strlen(out);
    size_t add = strlen(text);
    if (have + add + 1 > outLen) {
        SDL_strlcat(out, text, outLen);
        return false;
    }
    SDL_memcpy(out + have, text, add + 1);
    return true;
}

bool wbnGsEncodeAppend(char *out, size_t outLen, const char *value) {
    static const char hex[] = "0123456789ABCDEF";
    size_t have = strlen(out);
    for (const unsigned char *p = (const unsigned char *)value; *p != '\0'; p++) {
        unsigned char ch = *p;
        bool plain = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                     (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
                     ch == '.' || ch == '~';
        size_t need = plain ? 1 : 3;
        if (have + need + 1 > outLen) {
            out[have] = '\0';
            return false;
        }
        if (plain) {
            out[have++] = (char)ch;
        } else {
            out[have++] = '%';
            out[have++] = hex[ch >> 4];
            out[have++] = hex[ch & 0xF];
        }
    }
    out[have] = '\0';
    return true;
}

/* Appends "&name=" or "name=" at the start. */
static bool appendKey(char *out, size_t outLen, const char *name, bool array) {
    bool ok = true;
    if (out[0] != '\0') ok = appendRaw(out, outLen, "&") && ok;
    ok = appendRaw(out, outLen, name) && ok;
    if (array) ok = appendRaw(out, outLen, "[]") && ok;
    return appendRaw(out, outLen, "=") && ok;
}

/* A list parameter: comma-separated, or one name[]= entry per value when a
 * value holds a comma (the API has no escape for one). */
static bool appendList(char *out, size_t outLen, const char *name,
                       const char *const *values, int count) {
    bool hasComma = false;
    for (int i = 0; i < count; i++) {
        if (strchr(values[i], ',') != NULL) hasComma = true;
    }
    bool ok = true;
    if (hasComma) {
        for (int i = 0; i < count; i++) {
            ok = appendKey(out, outLen, name, true) && ok;
            ok = wbnGsEncodeAppend(out, outLen, values[i]) && ok;
        }
    } else {
        ok = appendKey(out, outLen, name, false) && ok;
        for (int i = 0; i < count; i++) {
            if (i > 0) ok = appendRaw(out, outLen, ",") && ok;
            ok = wbnGsEncodeAppend(out, outLen, values[i]) && ok;
        }
    }
    return ok;
}

static bool appendInt(char *out, size_t outLen, const char *name, int value) {
    char num[16];
    SDL_snprintf(num, sizeof(num), "%d", value);
    return appendKey(out, outLen, name, false) && appendRaw(out, outLen, num);
}

bool wbnGsBuildQuery(const WbnGsConditions *c, wbnGsSort sort, int page,
                     int limit, bool forWebsite, char *out, size_t outLen) {
    if (out == NULL || outLen == 0) return false;
    out[0] = '\0';
    bool ok = true;
    for (int pi = 0; pi < WBN_GS_PARAM_COUNT; pi++) {
        wbnGsParam p = (wbnGsParam)pi;
        const WbnGsSlot *s = &c->slot[p];
        if (!s->set) continue;
        const char *name = s_paramNames[p];
        switch (p) {
        case WBN_GS_MAP:
        case WBN_GS_MAP_LIKE:
            ok = appendKey(out, outLen, name, false) && ok;
            ok = wbnGsEncodeAppend(out, outLen, s->text) && ok;
            break;
        case WBN_GS_PLAYERS:
        case WBN_GS_PLAYERS_ANY:
        case WBN_GS_PLAYERS_NOT: {
            const char *vals[WBN_GS_MAX_NAMES];
            int n = s->numNames > WBN_GS_MAX_NAMES ? WBN_GS_MAX_NAMES : s->numNames;
            for (int i = 0; i < n; i++) vals[i] = s->names[i];
            ok = appendList(out, outLen, name, vals, n) && ok;
            break;
        }
        case WBN_GS_DATE:
        case WBN_GS_DATE_FROM:
        case WBN_GS_DATE_TO: {
            char d[16];
            SDL_snprintf(d, sizeof(d), "%04d-%02d-%02d", s->year, s->month, s->day);
            ok = appendKey(out, outLen, name, false) && ok;
            ok = appendRaw(out, outLen, d) && ok;
            break;
        }
        case WBN_GS_TYPE:
        case WBN_GS_TYPE_NOT: {
            const char *vals[NUM_TYPES];
            int n = 0;
            for (int i = 0; i < NUM_TYPES; i++) {
                if (s->types & s_types[i].bit) vals[n++] = s_types[i].key;
            }
            if (p == WBN_GS_TYPE) {
                ok = appendKey(out, outLen, name, false) && ok;
                ok = appendRaw(out, outLen, n > 0 ? vals[0] : "") && ok;
            } else {
                ok = appendList(out, outLen, name, vals, n) && ok;
            }
            break;
        }
        case WBN_GS_REPLAY:
            ok = appendKey(out, outLen, name, false) && ok;
            ok = appendRaw(out, outLen, s->number ? "yes" : "no") && ok;
            break;
        default:
            ok = appendInt(out, outLen, name, s->number) && ok;
            break;
        }
    }
    if (forWebsite) {
        if (sort != WBN_GS_SORT_NEWEST) {
            ok = appendKey(out, outLen, "sort", false) && ok;
            ok = appendRaw(out, outLen, wbnGsSortName(sort)) && ok;
        }
    } else {
        ok = appendKey(out, outLen, "sort", false) && ok;
        ok = appendRaw(out, outLen, wbnGsSortName(sort)) && ok;
        ok = appendInt(out, outLen, "page", page < 1 ? 1 : page) && ok;
        ok = appendInt(out, outLen, "limit", limit < 1 ? 1 : (limit > WBN_GS_MAX_LIMIT ? WBN_GS_MAX_LIMIT : limit)) && ok;
    }
    return ok;
}

bool wbnGsSearchPath(const WbnGsConditions *c, wbnGsSort sort, int page,
                     int limit, char *out, size_t outLen) {
    static const char prefix[] = "games/search?";
    if (out == NULL || outLen <= sizeof(prefix)) return false;
    SDL_strlcpy(out, prefix, outLen);
    size_t pl = sizeof(prefix) - 1;
    return wbnGsBuildQuery(c, sort, page, limit, false, out + pl, outLen - pl);
}

bool wbnGsWebsiteUrl(const WbnGsConditions *c, wbnGsSort sort,
                     char *out, size_t outLen) {
    char query[WBN_GS_QUERY_MAX];
    if (!wbnGsBuildQuery(c, sort, 1, 1, true, query, sizeof(query))) return false;
    int n;
    if (query[0] != '\0') {
        n = SDL_snprintf(out, outLen, "%s?%s", WBN_GS_WEBSITE_SEARCH, query);
    } else {
        n = SDL_snprintf(out, outLen, "%s", WBN_GS_WEBSITE_SEARCH);
    }
    return n >= 0 && (size_t)n < outLen;
}

/* ---- Reading an address ---- */

static int hexValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

/* Decodes len bytes of a query part ('+' is a space) into out. */
static void urlDecode(const char *in, size_t len, char *out, size_t outLen) {
    size_t o = 0;
    for (size_t i = 0; i < len && o + 1 < outLen; i++) {
        char ch = in[i];
        if (ch == '+') {
            out[o++] = ' ';
        } else if (ch == '%' && i + 2 < len && hexValue(in[i + 1]) >= 0 &&
                   hexValue(in[i + 2]) >= 0) {
            out[o++] = (char)(hexValue(in[i + 1]) * 16 + hexValue(in[i + 2]));
            i += 2;
        } else {
            out[o++] = ch;
        }
    }
    out[o] = '\0';
}

static bool parseInt(const char *text, int *out) {
    if (text[0] == '\0') return false;
    int v = 0;
    for (const char *p = text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') return false;
        if (v > 100000) return false;
        v = v * 10 + (*p - '0');
    }
    *out = v;
    return true;
}

static bool parseDate(const char *text, int *y, int *m, int *d) {
    /* YYYY-MM-DD exactly. */
    if (strlen(text) != 10 || text[4] != '-' || text[7] != '-') return false;
    char part[5];
    SDL_memcpy(part, text, 4); part[4] = '\0';
    if (!parseInt(part, y)) return false;
    SDL_memcpy(part, text + 5, 2); part[2] = '\0';
    if (!parseInt(part, m)) return false;
    SDL_memcpy(part, text + 8, 2); part[2] = '\0';
    if (!parseInt(part, d)) return false;
    return wbnGsDateValid(*y, *m, *d);
}

static int paramFromName(const char *name) {
    for (int p = 0; p < WBN_GS_PARAM_COUNT; p++) {
        if (strcmp(s_paramNames[p], name) == 0) return p;
    }
    return -1;
}

/* Values gathered for one parameter while reading an address. */
#define PARSE_MAX_VALUES 8
typedef struct {
    int  count;
    char values[PARSE_MAX_VALUES][WBN_GS_NAME_LEN * 2];
    bool overflow;
} ParsedValues;

/* Splits a comma list into pv, trimming spaces around each item. */
static void addValue(ParsedValues *pv, const char *value, size_t len) {
    while (len > 0 && *value == ' ') { value++; len--; }
    while (len > 0 && value[len - 1] == ' ') len--;
    if (pv->count >= PARSE_MAX_VALUES) { pv->overflow = true; return; }
    if (len >= sizeof(pv->values[0])) { pv->overflow = true; return; }
    SDL_memcpy(pv->values[pv->count], value, len);
    pv->values[pv->count][len] = '\0';
    pv->count++;
}

int wbnGsParseQuery(const char *address, WbnGsConditions *c,
                    wbnGsSort *sortOut, int *skippedOut) {
    int skipped = 0;
    if (skippedOut) *skippedOut = 0;
    if (address == NULL) return 0;

    /* Leading spaces from a paste, then everything after '?' when there is
     * one; a bare query has no '?'. A '#' ends the query. */
    while (*address == ' ' || *address == '\t' || *address == '\n' || *address == '\r') address++;
    const char *q = strchr(address, '?');
    q = q ? q + 1 : address;
    size_t qlen = strcspn(q, "# \t\r\n");

    ParsedValues *pv = (ParsedValues *)SDL_calloc(WBN_GS_PARAM_COUNT, sizeof(ParsedValues));
    if (pv == NULL) return 0;
    bool fromArray[WBN_GS_PARAM_COUNT] = { false };
    bool fromPlain[WBN_GS_PARAM_COUNT] = { false };
    bool haveSort = false;
    wbnGsSort sort = WBN_GS_SORT_NEWEST;

    size_t i = 0;
    while (i < qlen) {
        size_t end = i;
        while (end < qlen && q[end] != '&') end++;
        const char *pair = q + i;
        size_t plen = end - i;
        i = end + 1;
        if (plen == 0) continue;

        const char *eq = memchr(pair, '=', plen);
        size_t klen = eq ? (size_t)(eq - pair) : plen;
        char key[64];
        urlDecode(pair, klen < 63 ? klen : 63, key, sizeof(key));
        char value[1024];
        if (eq) {
            urlDecode(eq + 1, plen - klen - 1, value, sizeof(value));
        } else {
            value[0] = '\0';
        }

        bool array = false;
        size_t kl = strlen(key);
        if (kl > 2 && key[kl - 2] == '[' && key[kl - 1] == ']') {
            key[kl - 2] = '\0';
            array = true;
        }

        if (strcmp(key, "sort") == 0) {
            haveSort = true;
            sort = wbnGsSortFromName(value);
            continue;
        }
        if (strcmp(key, "page") == 0 || strcmp(key, "limit") == 0) continue;

        int p = paramFromName(key);
        if (p < 0 || value[0] == '\0') {
            skipped++;
            continue;
        }
        if (array) {
            fromArray[p] = true;
            addValue(&pv[p], value, strlen(value));
        } else {
            fromPlain[p] = true;
            if (wbnGsParamIsList((wbnGsParam)p)) {
                const char *v = value;
                for (;;) {
                    const char *comma = strchr(v, ',');
                    size_t n = comma ? (size_t)(comma - v) : strlen(v);
                    addValue(&pv[p], v, n);
                    if (!comma) break;
                    v = comma + 1;
                }
            } else {
                addValue(&pv[p], value, strlen(value));
            }
        }
    }

    WbnGsConditions read;
    wbnGsInit(&read);
    int loaded = 0;
    for (int p = 0; p < WBN_GS_PARAM_COUNT; p++) {
        ParsedValues *v = &pv[p];
        if (v->count == 0) continue;
        /* The server refuses a parameter given both ways, a single-value
         * one given twice, and a list too long, so they are skipped here
         * as well rather than read as something else. */
        if ((fromArray[p] && fromPlain[p]) || v->overflow ||
            (!wbnGsParamIsList((wbnGsParam)p) && v->count != 1)) {
            skipped++;
            continue;
        }
        if (loaded >= WBN_GS_MAX_CONDITIONS) {
            skipped++;
            continue;
        }
        WbnGsSlot *s = &read.slot[p];
        bool ok = false;
        switch ((wbnGsParam)p) {
        case WBN_GS_MAP:
        case WBN_GS_MAP_LIKE:
            ok = strlen(v->values[0]) < WBN_GS_TEXT_LEN;
            if (ok) SDL_strlcpy(s->text, v->values[0], sizeof(s->text));
            break;
        case WBN_GS_PLAYERS:
        case WBN_GS_PLAYERS_ANY:
        case WBN_GS_PLAYERS_NOT:
            ok = v->count <= WBN_GS_MAX_NAMES;
            for (int k = 0; ok && k < v->count; k++) {
                /* A repeated name is dropped, not refused. */
                if (!wbnGsAddName(s, v->values[k])) {
                    bool dup = false;
                    for (int j = 0; j < s->numNames; j++) {
                        if (SDL_strcasecmp(s->names[j], v->values[k]) == 0) dup = true;
                    }
                    if (!dup) ok = false;
                }
            }
            break;
        case WBN_GS_DATE:
        case WBN_GS_DATE_FROM:
        case WBN_GS_DATE_TO:
            ok = parseDate(v->values[0], &s->year, &s->month, &s->day);
            break;
        case WBN_GS_TYPE:
            s->types = wbnGsTypeFromKey(v->values[0]);
            ok = s->types != 0;
            break;
        case WBN_GS_TYPE_NOT:
            ok = true;
            for (int k = 0; k < v->count; k++) {
                unsigned bit = wbnGsTypeFromKey(v->values[k]);
                if (bit == 0) ok = false;
                s->types |= bit;
            }
            break;
        case WBN_GS_REPLAY:
            if (SDL_strcasecmp(v->values[0], "yes") == 0) { s->number = 1; ok = true; }
            else if (SDL_strcasecmp(v->values[0], "no") == 0) { s->number = 0; ok = true; }
            break;
        default:
            ok = parseInt(v->values[0], &s->number);
            break;
        }
        if (ok) ok = wbnGsSlotValid((wbnGsParam)p, s);
        if (!ok) {
            SDL_memset(s, 0, sizeof(*s));
            skipped++;
            continue;
        }
        wbnGsMarkSet(&read, (wbnGsParam)p);
        loaded++;
    }
    SDL_free(pv);

    if (skippedOut) *skippedOut = skipped;
    if (loaded > 0 || haveSort) {
        *c = read;
        if (sortOut) *sortOut = sort;
    }
    return loaded;
}

/* ---- Chips ---- */

bool wbnGsChipValue(const WbnGsConditions *c, wbnGsParam p,
                    char *out, size_t outLen) {
    if (out == NULL || outLen == 0) return false;
    out[0] = '\0';
    if ((int)p < 0 || p >= WBN_GS_PARAM_COUNT) return false;
    const WbnGsSlot *s = &c->slot[p];
    switch (p) {
    case WBN_GS_MAP:
    case WBN_GS_MAP_LIKE:
        SDL_strlcpy(out, s->text, outLen);
        return true;
    case WBN_GS_PLAYERS:
    case WBN_GS_PLAYERS_ANY:
    case WBN_GS_PLAYERS_NOT:
        for (int i = 0; i < s->numNames; i++) {
            if (i > 0) SDL_strlcat(out, ", ", outLen);
            SDL_strlcat(out, s->names[i], outLen);
        }
        return true;
    case WBN_GS_DATE:
    case WBN_GS_DATE_FROM:
    case WBN_GS_DATE_TO:
        SDL_snprintf(out, outLen, "%04d-%02d-%02d", s->year, s->month, s->day);
        return true;
    case WBN_GS_TYPE:
    case WBN_GS_TYPE_NOT:
    case WBN_GS_REPLAY:
        return false;
    default:
        SDL_snprintf(out, outLen, "%d", s->number);
        return true;
    }
}

/* ---- Dates ---- */

static bool isLeap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

int wbnGsDaysInMonth(int year, int month) {
    static const int days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month < 1 || month > 12) return 0;
    if (month == 2 && isLeap(year)) return 29;
    return days[month - 1];
}

bool wbnGsDateValid(int year, int month, int day) {
    return year >= 1970 && year <= 2200 && month >= 1 && month <= 12 &&
           day >= 1 && day <= wbnGsDaysInMonth(year, month);
}

/* Days since 1970-01-01 of a civil date, and back (Howard Hinnant's
 * algorithms, which hold for any year). */
static int64_t daysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civilFromDays(int64_t z, int *y, int *m, int *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t dd = doy - (153 * mp + 2) / 5 + 1;
    int64_t mm = mp + (mp < 10 ? 3 : -9);
    *y = (int)(yy + (mm <= 2));
    *m = (int)mm;
    *d = (int)dd;
}

void wbnGsDateAddDays(int *year, int *month, int *day, int days) {
    int64_t z = daysFromCivil(*year, *month, *day) + days;
    civilFromDays(z, year, month, day);
}

void wbnGsDateStep(int *year, int *month, int *day, int unit, int delta) {
    if (unit == 2) {
        wbnGsDateAddDays(year, month, day, delta);
        return;
    }
    int y = *year, m = *month;
    if (unit == 0) {
        y += delta;
    } else {
        int months = y * 12 + (m - 1) + delta;
        y = months / 12;
        m = months % 12 + 1;
    }
    int dim = wbnGsDaysInMonth(y, m);
    *year = y;
    *month = m;
    if (*day > dim) *day = dim;
    if (*day < 1) *day = 1;
}

void wbnGsDateFromUnix(int64_t unixSeconds, int *year, int *month, int *day) {
    int64_t days = unixSeconds >= 0 ? unixSeconds / 86400
                                    : -((-unixSeconds + 86399) / 86400);
    civilFromDays(days, year, month, day);
}

void wbnGsUtcParts(int64_t unixSeconds, int *year, int *month, int *day,
                   int *hour, int *minute) {
    wbnGsDateFromUnix(unixSeconds, year, month, day);
    int64_t secs = unixSeconds % 86400;
    if (secs < 0) secs += 86400;
    if (hour) *hour = (int)(secs / 3600);
    if (minute) *minute = (int)((secs % 3600) / 60);
}

wbnGsAgoUnit wbnGsAgo(int64_t unixSeconds, int64_t now, int *count) {
    static const struct { int64_t seconds; wbnGsAgoUnit unit; } units[] = {
        { 365 * 86400, WBN_GS_AGO_YEARS },
        { 30 * 86400,  WBN_GS_AGO_MONTHS },
        { 86400,       WBN_GS_AGO_DAYS },
        { 3600,        WBN_GS_AGO_HOURS },
        { 60,          WBN_GS_AGO_MINUTES },
    };
    int64_t age = now - unixSeconds;
    for (size_t i = 0; i < sizeof(units) / sizeof(units[0]); i++) {
        if (age >= units[i].seconds) {
            *count = (int)(age / units[i].seconds);
            return units[i].unit;
        }
    }
    *count = 0;
    return WBN_GS_AGO_NOW;
}

/* ---- Layout ---- */

bool wbnGsWideLayout(float widthEm, float heightEm) {
    return widthEm >= 50.0f && heightEm >= 28.0f;
}

/* ---- The answer ---- */

static void copyString(const cJSON *obj, const char *name, char *out, size_t outLen) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, name);
    if (cJSON_IsString(v) && v->valuestring != NULL) {
        SDL_strlcpy(out, v->valuestring, outLen);
    }
}

/* The most a count, a length in seconds or a page number is read as. The
 * server's real values are far below it; it keeps a wrong one inside an
 * int, with room to multiply a page number by the page size. */
#define READ_INT_MAX   10000000
/* The latest time read: the end of the year 9999. */
#define READ_TIME_MAX  INT64_C(253402300799)
/* The largest log size read: 1 TiB. */
#define READ_SIZE_MAX  (INT64_C(1) << 40)

/* A number, or fallback when it is missing or null, kept between lo and
 * hi. The server's JSON is not trusted: a number too large for the type it
 * is read into cannot be cast, so it is moved to the nearest limit first.
 * A value that is not a number at all (NaN) reads as lo. */
static double readNumber(const cJSON *obj, const char *name, double fallback,
                         double lo, double hi) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, name);
    double d = cJSON_IsNumber(v) ? v->valuedouble : fallback;
    if (!(d >= lo)) return lo;
    if (d > hi) return hi;
    return d;
}

static int readInt(const cJSON *obj, const char *name, int fallback, int lo) {
    return (int)readNumber(obj, name, fallback, lo, READ_INT_MAX);
}

static int readNames(const cJSON *obj, const char *name,
                     char (*out)[WBN_GE_NAME_LEN], int max) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(obj, name);
    int n = 0;
    if (!cJSON_IsArray(arr)) return 0;
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, arr) {
        if (n >= max) break;
        if (cJSON_IsString(it) && it->valuestring != NULL) {
            SDL_strlcpy(out[n], it->valuestring, WBN_GE_NAME_LEN);
            n++;
        }
    }
    return n;
}

void wbnGameEntryParse(const cJSON *obj, WbnGameEntry *e) {
    SDL_memset(e, 0, sizeof(*e));
    e->playLengthSeconds = -1;
    e->totalPlayers = -1;
    e->accountPlayers = -1;
    e->guests = -1;
    e->lengthSeconds = -1;
    if (!cJSON_IsObject(obj)) return;

    copyString(obj, "key", e->key, sizeof(e->key));
    copyString(obj, "map", e->map, sizeof(e->map));
    copyString(obj, "game_type", e->gameType, sizeof(e->gameType));
    copyString(obj, "version", e->version, sizeof(e->version));
    e->numNames = readNames(obj, "players", e->players, WBN_GE_MAX_NAMES);
    e->numPlayers = readInt(obj, "num_players", 0, 0);
    e->startTime = (int64_t)readNumber(obj, "start_time", 0, 0, (double)READ_TIME_MAX);
    e->endTime = (int64_t)readNumber(obj, "end_time", 0, 0, (double)READ_TIME_MAX);
    e->gameLengthSeconds = readInt(obj, "game_length_seconds", 0, 0);
    e->playLengthSeconds = readInt(obj, "play_length_seconds", -1, -1);
    e->logAvailable = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(obj, "log_available"));
    e->logSize = (int64_t)readNumber(obj, "log_size", 0, 0, (double)READ_SIZE_MAX);
    copyString(obj, "log_size_formatted", e->logSizeFormatted, sizeof(e->logSizeFormatted));
    e->rating = (float)readNumber(obj, "rating", 0, 0, WBN_GS_RATING_HIGH);
    e->numRatings = readInt(obj, "num_ratings", 0, 0);
    e->numDownloads = readInt(obj, "num_downloads", 0, 0);
    e->mapId = readInt(obj, "map_id", 0, 0);
    copyString(obj, "map_md5", e->mapMd5, sizeof(e->mapMd5));
    copyString(obj, "game_type_key", e->gameTypeKey, sizeof(e->gameTypeKey));
    e->totalPlayers = readInt(obj, "total_players", -1, -1);
    e->accountPlayers = readInt(obj, "account_players", -1, -1);
    /* Players without an account: never below 0. A log from logs/... has
     * none of the three; given the other two, it is their difference. */
    const cJSON *guests = cJSON_GetObjectItemCaseSensitive(obj, "guests");
    if (cJSON_IsNumber(guests)) {
        e->guests = readInt(obj, "guests", 0, 0);
    } else if (e->totalPlayers >= 0 && e->accountPlayers >= 0) {
        e->guests = e->totalPlayers > e->accountPlayers ? e->totalPlayers - e->accountPlayers : 0;
    }
    e->numMatched = readNames(obj, "matched_players", e->matched,
                              (int)(sizeof(e->matched) / sizeof(e->matched[0])));
    e->lengthSeconds = readInt(obj, "length_seconds", -1, -1);
    copyString(obj, "length_kind", e->lengthKind, sizeof(e->lengthKind));
    copyString(obj, "length_display", e->lengthDisplay, sizeof(e->lengthDisplay));
    copyString(obj, "download_path", e->downloadPath, sizeof(e->downloadPath));
    if (e->numRatings <= 0) e->rating = 0.0f;
}

bool wbnGameEntryMatched(const WbnGameEntry *e, const char *name) {
    for (int i = 0; i < e->numMatched; i++) {
        if (SDL_strcasecmp(e->matched[i], name) == 0) return true;
    }
    return false;
}

static bool keyIsHex32(const char *key) {
    if (strlen(key) != 32) return false;
    for (int i = 0; i < 32; i++) {
        if (hexValue(key[i]) < 0) return false;
    }
    return true;
}

void wbnGsParseResponse(int httpStatus, const char *body, int retryAfter,
                        WbnGsResult *out) {
    SDL_memset(out, 0, sizeof(*out));
    out->httpStatus = httpStatus;
    out->page = 1;

    if (httpStatus == -2) {
        out->kind = WBN_GS_RESULT_CANCELLED;
        return;
    }
    if (httpStatus < 0) {
        out->kind = WBN_GS_RESULT_NETWORK;
        return;
    }

    cJSON *json = body ? cJSON_Parse(body) : NULL;

    if (httpStatus != 200) {
        switch (httpStatus) {
        case 400: out->kind = WBN_GS_RESULT_BAD_REQUEST; break;
        case 429: out->kind = WBN_GS_RESULT_RATE_LIMITED; break;
        case 503: out->kind = WBN_GS_RESULT_UNAVAILABLE; break;
        default:  out->kind = WBN_GS_RESULT_HTTP_ERROR; break;
        }
        if (httpStatus == 429 || httpStatus == 503) {
            /* No Retry-After: a minute, what the server sends for a 503. */
            out->retryAfter = retryAfter > 0 ? retryAfter : 60;
        }
        if (cJSON_IsObject(json)) {
            copyString(json, "error", out->error, sizeof(out->error));
            const cJSON *errs = cJSON_GetObjectItemCaseSensitive(json, "errors");
            const cJSON *it = NULL;
            if (cJSON_IsArray(errs)) {
                cJSON_ArrayForEach(it, errs) {
                    if (out->numErrors >= WBN_GS_MAX_ERRORS) break;
                    if (!cJSON_IsObject(it)) continue;
                    WbnGsParamError *pe = &out->errors[out->numErrors];
                    copyString(it, "parameter", pe->parameter, sizeof(pe->parameter));
                    copyString(it, "message", pe->message, sizeof(pe->message));
                    if (pe->message[0] == '\0') continue;
                    out->numErrors++;
                }
            }
        }
        cJSON_Delete(json);
        return;
    }

    if (!cJSON_IsObject(json)) {
        out->kind = WBN_GS_RESULT_PARSE_ERROR;
        cJSON_Delete(json);
        return;
    }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(json, "games");
    if (!cJSON_IsArray(arr)) arr = cJSON_GetObjectItemCaseSensitive(json, "logs");
    if (!cJSON_IsArray(arr)) {
        out->kind = WBN_GS_RESULT_PARSE_ERROR;
        cJSON_Delete(json);
        return;
    }
    /* The server puts at most WBN_GS_MAX_LIMIT games on a page. The array's
     * length is not trusted to size the allocation: what is past that many
     * is not read. */
    int n = cJSON_GetArraySize(arr);
    if (n > WBN_GS_MAX_LIMIT) n = WBN_GS_MAX_LIMIT;
    if (n > 0) {
        out->games = (WbnGameEntry *)SDL_calloc((size_t)n, sizeof(WbnGameEntry));
        if (out->games == NULL) {
            out->kind = WBN_GS_RESULT_PARSE_ERROR;
            cJSON_Delete(json);
            return;
        }
    }
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, arr) {
        if (out->numGames >= n) break;
        WbnGameEntry *e = &out->games[out->numGames];
        wbnGameEntryParse(it, e);
        /* The key goes into "logs/<key>", "logs/<key>/download" and the
         * downloaded file's name, so a game whose key is not 32 hex digits
         * is left out of the list. */
        if (!keyIsHex32(e->key)) continue;
        out->numGames++;
    }

    out->total = readInt(json, "total", out->numGames, 0);
    out->totalPages = readInt(json, "total_pages", out->numGames > 0 ? 1 : 0, 0);
    out->page = readInt(json, "page", 1, 1);
    out->limit = readInt(json, "limit", 0, 0);
    out->maxResults = readInt(json, "max_results", WBN_GS_MAX_RESULTS, 0);
    const cJSON *hn = cJSON_GetObjectItemCaseSensitive(json, "has_next");
    out->hasNext = cJSON_IsBool(hn) ? cJSON_IsTrue(hn) : (out->page < out->totalPages);
    out->totalCapped = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "total_capped"));
    copyString(json, "sort", out->sort, sizeof(out->sort));
    const cJSON *warns = cJSON_GetObjectItemCaseSensitive(json, "warnings");
    if (cJSON_IsArray(warns)) {
        cJSON_ArrayForEach(it, warns) {
            if (out->numWarnings >= WBN_GS_MAX_WARNINGS) break;
            if (cJSON_IsString(it) && it->valuestring != NULL && it->valuestring[0] != '\0') {
                SDL_strlcpy(out->warnings[out->numWarnings++], it->valuestring, WBN_GS_MSG_LEN);
            }
        }
    }
    out->kind = WBN_GS_RESULT_OK;
    cJSON_Delete(json);
}

void wbnGsResultFree(WbnGsResult *r) {
    if (r == NULL) return;
    SDL_free(r->games);
    r->games = NULL;
    r->numGames = 0;
}

void wbnGsKeepEndedAfter(WbnGsResult *r, int64_t endedAfter) {
    if (r->kind != WBN_GS_RESULT_OK || endedAfter <= 0) return;
    int kept = 0;
    for (int i = 0; i < r->numGames; i++) {
        if (wbnGameEntryTime(&r->games[i]) < endedAfter) continue;
        if (kept != i) r->games[kept] = r->games[i];
        kept++;
    }
    if (kept == r->numGames) return;
    r->numGames = kept;
    if (r->page <= 1 && !r->hasNext) {
        r->total = kept;
        r->totalCapped = false;
    } else if (strcmp(r->sort, wbnGsSortName(WBN_GS_SORT_NEWEST)) == 0 && r->limit > 0) {
        r->total = (r->page - 1) * r->limit + kept;
        r->totalPages = r->page;
        r->hasNext = false;
        r->totalCapped = false;
    }
}

/* ---- Sorting the games on a page ---- */

int64_t wbnGameEntryTime(const WbnGameEntry *e) {
    return e->endTime > 0 ? e->endTime : e->startTime;
}

int wbnGameEntryPlayers(const WbnGameEntry *e) {
    return e->totalPlayers >= 0 ? e->totalPlayers : e->numPlayers;
}

int wbnGameEntryLength(const WbnGameEntry *e) {
    if (e->lengthSeconds >= 0) return e->lengthSeconds;
    return e->gameLengthSeconds > 0 ? e->gameLengthSeconds : -1;
}

int wbnGsCompareGames(const WbnGameEntry *a, const WbnGameEntry *b,
                      wbnGsColumn col, bool descending) {
    int64_t va, vb;
    switch (col) {
    case WBN_GS_COL_MAP: {
        if (a->map[0] == '\0' || b->map[0] == '\0') {
            return (a->map[0] == '\0') - (b->map[0] == '\0');
        }
        int r = SDL_strcasecmp(a->map, b->map);
        return descending ? -r : r;
    }
    case WBN_GS_COL_PLAYERS:
        va = wbnGameEntryPlayers(a);
        vb = wbnGameEntryPlayers(b);
        break;
    case WBN_GS_COL_LENGTH:
        va = wbnGameEntryLength(a);
        vb = wbnGameEntryLength(b);
        break;
    case WBN_GS_COL_ENDED:
        va = wbnGameEntryTime(a);
        vb = wbnGameEntryTime(b);
        if (va <= 0) va = -1;
        if (vb <= 0) vb = -1;
        break;
    default:
        return 0;
    }
    if (va == vb) return 0;
    if (va < 0) return 1;
    if (vb < 0) return -1;
    return ((va < vb) != descending) ? -1 : 1;
}

void wbnGsColumnPressed(wbnGsColumn pressed, wbnGsColumn *col, bool *descending) {
    bool first = pressed != WBN_GS_COL_MAP;
    if (*col != pressed) {
        *col = pressed;
        *descending = first;
    } else if (*descending == first) {
        *descending = !first;
    } else {
        *col = WBN_GS_COL_NONE;
        *descending = false;
    }
}
