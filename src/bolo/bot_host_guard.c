/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The Bot Host guard rules (bot_host_guard.h). */

#include "bot_host_guard.h"
#include "control_event.h" /* BOT_HOST_BRAIN_NOTE_* */

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>  /* SDL_strlcpy, SDL_strcmp */

/* ---- Init tokens ------------------------------------------------------- */

static bool guardName(const char *s) {
    size_t n = 0;
    if (s == NULL || *s == '\0') return false;
    for (; *s != '\0'; s++, n++) {
        char c = *s;
        if (n >= BOT_HOST_TOKEN_NAME_MAX) return false;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

/* One decimal integer lo..hi of at most 3 digits, the whole of [s, end). */
static bool guardInt(const char *s, const char *end, int lo, int hi) {
    int v = 0, n = 0;
    if (s >= end) return false;
    for (; s < end; s++, n++) {
        if (*s < '0' || *s > '9' || n >= 3) return false;
        v = v * 10 + (*s - '0');
    }
    return v >= lo && v <= hi;
}

/* minParts..maxParts integers lo..hi joined by '/'. */
static bool guardIntList(const char *s, int minParts, int maxParts, int lo,
                         int hi) {
    int parts = 0;
    for (;;) {
        const char *slash = strchr(s, '/');
        const char *end = slash != NULL ? slash : s + strlen(s);
        if (!guardInt(s, end, lo, hi)) return false;
        parts++;
        if (parts > maxParts) return false;
        if (slash == NULL) break;
        s = slash + 1;
    }
    return parts >= minParts;
}

/* 0 < x <= 10: digits with at most one '.', at most 8 characters. */
static bool guardRefuel(const char *s) {
    size_t n = strlen(s);
    int dots = 0;
    size_t i;
    double v;
    if (n == 0 || n > 8) return false;
    for (i = 0; i < n; i++) {
        if (s[i] == '.') {
            if (++dots > 1) return false;
        } else if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }
    if (s[0] == '.' || s[n - 1] == '.') return false;
    v = atof(s);
    return v > 0.0 && v <= 10.0;
}

static const char *const guardWords[] = {
    "survivor", "horde", "normal", "ammoless", "noammo", "suicider",
    "nosuicider", "noblitz", "blitzonly", "noclaimdead",
};

static bool guardIsWord(const char *s) {
    size_t i;
    for (i = 0; i < sizeof(guardWords) / sizeof(guardWords[0]); i++) {
        if (strcmp(s, guardWords[i]) == 0) return true;
    }
    return false;
}

/* tok with no spaces. */
static bool guardTokenBare(const char *tok) {
    const char *eq = strchr(tok, '=');
    char key[BOT_HOST_TOKEN_NAME_MAX + 1];
    const char *val;
    size_t kl;

    if (eq == NULL) return guardIsWord(tok);
    kl = (size_t)(eq - tok);
    if (kl == 0 || kl > BOT_HOST_TOKEN_NAME_MAX) return false;
    memcpy(key, tok, kl);
    key[kl] = '\0';
    val = eq + 1;
    if (strcmp(key, "mode") == 0 || strcmp(key, "difficulty") == 0 ||
        strcmp(key, "preset") == 0) {
        return guardName(val);
    }
    if (strcmp(key, "portfolio") == 0) return guardIntList(val, 3, 4, 0, 100);
    if (strcmp(key, "blitz") == 0) {
        return strcmp(val, "default") == 0 || guardIntList(val, 1, 2, 1, 16);
    }
    if (strcmp(key, "blitzsuiciders") == 0) {
        return guardInt(val, val + strlen(val), 0, 16);
    }
    if (strcmp(key, "refuel") == 0) return guardRefuel(val);
    if (strcmp(key, "peace") == 0) {
        return guardIntList(val, 1, 16, 0, 15);
    }
    return false;
}

bool botHostInitTokenAllowed(const char *tok) {
    char buf[160];
    size_t n = 0;
    if (tok == NULL) return false;
    for (; *tok != '\0'; tok++) {
        if (*tok == ' ' || *tok == '\t' || *tok == '\r' || *tok == '\n' ||
            *tok == '\f' || *tok == '\v') {
            continue;
        }
        if (*tok == ';' || *tok == ',') return false;
        if (n + 1 >= sizeof(buf)) return false;
        buf[n++] = *tok;
    }
    buf[n] = '\0';
    /* An empty token (two separators in a row) is nothing to the brain. */
    if (n == 0) return true;
    return guardTokenBare(buf);
}

bool botHostInitArgAllowed(const char *arg) {
    char tok[160];
    const char *p = arg;
    if (arg == NULL) return true;
    for (;;) {
        const char *end = p;
        size_t n;
        while (*end != '\0' && *end != ';' && *end != ',') end++;
        n = (size_t)(end - p);
        if (n >= sizeof(tok)) return false;
        memcpy(tok, p, n);
        tok[n] = '\0';
        if (!botHostInitTokenAllowed(tok)) return false;
        if (*end == '\0') break;
        p = end + 1;
    }
    return true;
}

bool botHostInitTableAllowed(const ScnTable *t) {
    int i;
    if (t == NULL) return true;
    for (i = 0; i < t->count && i < SCN_TABLE_MAX; i++) {
        const char *k = t->kv[i].key;
        const char *v = t->kv[i].value;
        char tok[SCN_TABLE_KEY_LEN + SCN_TABLE_VALUE_LEN + 2];
        if (k[0] == '\0') continue;
        /* Every key must be a plain name. The brain joins each key and value
         * into a k=v token, so a key that holds '=' or ';' could carry a
         * token this list never sees. Check the key before any value. */
        if (!guardName(k)) return false;
        if (guardIsWord(k)) {
            if (strcmp(v, "1") == 0 || v[0] == '\0' ||
                strcmp(v, "true") == 0 || strcmp(v, "0") == 0 ||
                strcmp(v, "false") == 0) {
                continue;   /* the bare word, or nothing */
            }
        }
        /* Any other key written false is checked as k=false like any other
         * value: the brain drops it, but this list does not rely on that. */
        SDL_snprintf(tok, sizeof(tok), "%s=%s", k, v);
        if (!botHostInitArgAllowed(tok)) return false;
    }
    return true;
}

/* ---- Placement --------------------------------------------------------- */

bool botHostSeatMayRunOn(const BotHostSeatFit *f) {
    if (f == NULL) return false;
    if (f->playerHost && !f->culled && !f->fullMapOk) return false;
    if (f->officialOnly && !f->brainInPlace &&
        !(f->runsInstalled && f->defaultBrain)) {
        return false;
    }
    if (f->playerHost && f->officialOnly && !f->tokensAllowed) return false;
    return true;
}

bool botHostPackReqAllInstall(const uint8_t *bits, size_t bitsLen,
                              uint16_t fileCount, uint16_t fromInstall) {
    size_t i;
    if (bits == NULL || fileCount == 0) return false;
    for (i = 0; i < bitsLen; i++) {
        if (bits[i] != 0) return false;
    }
    return fromInstall == fileCount;
}

/* ---- Release mode: the brain a host runs -------------------------------- */

/* The brain the lobby gives a new bot (lobbyDefaultBrainIdx). */
#define BOT_HOST_DEFAULT_BRAIN "GoalHunter"

static int releaseFind(const char *name, const char *const *installed,
                       int count) {
    int i;
    if (name == NULL || name[0] == '\0') return -1;
    for (i = 0; i < count; i++) {
        if (installed[i] != NULL && SDL_strcasecmp(installed[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

int botHostReleaseBrainPick(const char *serverBrain, bool same,
                            const char *const *installed, int count,
                            char *run, size_t runSz) {
    int i;
    if (run != NULL && runSz > 0) run[0] = '\0';
    if (installed == NULL || count < 0) count = 0;
    if (same && serverBrain != NULL && serverBrain[0] != '\0') {
        if (run != NULL) SDL_strlcpy(run, serverBrain, runSz);
        return BOT_HOST_BRAIN_NOTE_SAME;
    }
    i = releaseFind(serverBrain, installed, count);
    if (i >= 0) {
        if (run != NULL) SDL_strlcpy(run, installed[i], runSz);
        return BOT_HOST_BRAIN_NOTE_DIFFERS;
    }
    i = releaseFind(BOT_HOST_DEFAULT_BRAIN, installed, count);
    if (i < 0) {
        for (i = 0; i < count && (installed[i] == NULL ||
                                  installed[i][0] == '\0'); i++) {
        }
    }
    if (i >= count) return BOT_HOST_BRAIN_NOTE_NONE;
    if (run != NULL) SDL_strlcpy(run, installed[i], runSz);
    return BOT_HOST_BRAIN_NOTE_MISSING;
}

bool botHostInstallOnlyOffersSlots(int brain, const bool *inPlace,
                                   int count) {
    int b;
    if (inPlace == NULL || count <= 0) return false;
    if (brain >= 0) return brain < count && inPlace[brain];
    for (b = 0; b < count; b++) {
        if (inPlace[b]) return true;
    }
    return false;
}

bool botHostReleaseOffersSlots(int status) {
    return status == BOT_HOST_BRAIN_NOTE_SAME ||
           status == BOT_HOST_BRAIN_NOTE_DIFFERS ||
           status == BOT_HOST_BRAIN_NOTE_MISSING;
}

/* ---- Brain files from a server ----------------------------------------- */

bool botHostManifestMustWait(bool haveLast, uint32_t lastMs, uint32_t nowMs) {
    return haveLast && (uint32_t)(nowMs - lastMs) < BOT_HOST_MANIFEST_GAP_MS;
}

bool botHostSyncTakesData(const BotHostSyncTake *s, int kind, uint32_t gen) {
    if (s == NULL) return false;
    if (s->officialOnly || s->installOnly || s->refused) return false;
    if (!s->haveManifest || s->ready || gen != s->gen) return false;
    if (kind == BOT_HOST_SYNC_DATA_PACK) return s->packMode;
    return kind == BOT_HOST_SYNC_DATA_CHUNK;
}

/* ---- Same-computer salts ----------------------------------------------- */

void botHostSaltLimitInit(BotHostSaltLimit *l) {
    if (l == NULL) return;
    l->answered = 0;
    l->lastMs = 0;
}

bool botHostSaltLimitTake(BotHostSaltLimit *l, uint32_t nowMs) {
    if (l == NULL) return false;
    if (l->answered >= BOT_HOST_SALT_MAX_PER_CONN) return false;
    if (l->answered > 0 && nowMs - l->lastMs < BOT_HOST_SALT_MIN_GAP_MS) {
        return false;
    }
    l->answered++;
    l->lastMs = nowMs;
    return true;
}

/* ---- Download resets -------------------------------------------------- */

void botHostResetLimitInit(BotHostResetLimit *l) {
    if (l == NULL) return;
    l->resets = 0;
}

bool botHostResetLimitTake(BotHostResetLimit *l) {
    if (l == NULL) return false;
    if (l->resets >= BOT_HOST_RESET_MAX_PER_LIST) return false;
    l->resets++;
    return true;
}

/* ---- Recording uploads ------------------------------------------------- */

void botHostRecAskedInit(BotHostRecAsked *a) {
    if (a != NULL) memset(a, 0, sizeof(*a));
}

/* The entry of block for that host, or NULL. */
static BotHostRecAskedEntry *recAskedFind(const BotHostRecAsked *a,
                                          const char *block, const char *host,
                                          const char *addr, bool playerHost) {
    int i;
    if (a == NULL || block == NULL || host == NULL || addr == NULL) return NULL;
    for (i = 0; i < a->count; i++) {
        const BotHostRecAskedEntry *e = &a->e[i];
        if (e->playerHost == playerHost && strcmp(e->block, block) == 0 &&
            strcmp(e->host, host) == 0 && strcmp(e->addr, addr) == 0) {
            return (BotHostRecAskedEntry *)e;
        }
    }
    return NULL;
}

/* Entries and merges of one block for one address and kind, all names. */
static void recAskedAddrTotals(const BotHostRecAsked *a, const char *block,
                               const char *addr, bool playerHost,
                               int *entries, int *merges) {
    int i;
    *entries = 0;
    *merges = 0;
    for (i = 0; i < a->count; i++) {
        const BotHostRecAskedEntry *e = &a->e[i];
        if (e->playerHost != playerHost || strcmp(e->block, block) != 0 ||
            strcmp(e->addr, addr) != 0) {
            continue;
        }
        (*entries)++;
        *merges += e->merges;
    }
}

void botHostRecAskedNote(BotHostRecAsked *a, const char *block,
                         const char *host, const char *addr, bool playerHost) {
    BotHostRecAskedEntry *e;
    int entries, merges;
    if (a == NULL || block == NULL || host == NULL || addr == NULL ||
        block[0] == '\0') {
        return;
    }
    if (botHostRecAskedHas(a, block, host, addr, playerHost)) return;
    recAskedAddrTotals(a, block, addr, playerHost, &entries, &merges);
    if (entries >= BOT_HOST_REC_NAMES_MAX) return;
    if (a->count < BOT_HOST_REC_ASKED_MAX) {
        e = &a->e[a->count++];
    } else {
        e = &a->e[a->next];
        a->next = (a->next + 1) % BOT_HOST_REC_ASKED_MAX;
    }
    memset(e, 0, sizeof(*e));
    SDL_strlcpy(e->block, block, sizeof(e->block));
    SDL_strlcpy(e->host, host, sizeof(e->host));
    SDL_strlcpy(e->addr, addr, sizeof(e->addr));
    e->playerHost = playerHost;
}

bool botHostRecAskedHas(const BotHostRecAsked *a, const char *block,
                        const char *host, const char *addr, bool playerHost) {
    return recAskedFind(a, block, host, addr, playerHost) != NULL;
}

BotHostRecUpload botHostRecAskedUpload(const BotHostRecAsked *a,
                                       const char *block, const char *host,
                                       const char *addr, bool playerHost) {
    int entries, merges;
    if (recAskedFind(a, block, host, addr, playerHost) == NULL) {
        return BOT_HOST_REC_UPLOAD_NOT_ASKED;
    }
    recAskedAddrTotals(a, block, addr, playerHost, &entries, &merges);
    if (merges >= BOT_HOST_REC_MERGES_MAX) return BOT_HOST_REC_UPLOAD_TOO_MANY;
    return BOT_HOST_REC_UPLOAD_OK;
}

void botHostRecAskedMergeStarted(BotHostRecAsked *a, const char *block,
                                 const char *host, const char *addr,
                                 bool playerHost) {
    BotHostRecAskedEntry *e = recAskedFind(a, block, host, addr, playerHost);
    if (e != NULL && e->merges < 255) e->merges++;
}

bool botHostRecAskedPlace(BotHostRecAsked *a, const char *block,
                          const char *host, const char *addr,
                          bool playerHost, uint8_t slot, uint16_t gen) {
    BotHostRecAskedEntry *e = recAskedFind(a, block, host, addr, playerHost);
    int i;
    if (e == NULL) return false;
    for (i = 0; i < e->placeCount; i++) {
        if (e->placeSlot[i] == slot && e->placeGen[i] == gen) return true;
    }
    if (e->placeCount >= BOT_HOST_REC_PLACES_MAX) return false;
    e->placeSlot[e->placeCount] = slot;
    e->placeGen[e->placeCount] = gen;
    e->placeCount++;
    return true;
}

bool botHostRecAskedPlaced(const BotHostRecAsked *a, const char *block,
                           const char *host, const char *addr,
                           bool playerHost, uint8_t slot, uint16_t gen) {
    const BotHostRecAskedEntry *e =
        recAskedFind(a, block, host, addr, playerHost);
    int i;
    if (e == NULL) return false;
    for (i = 0; i < e->placeCount; i++) {
        if (e->placeSlot[i] == slot && e->placeGen[i] == gen) return true;
    }
    return false;
}

int botHostRecAskedPlaces(const BotHostRecAsked *a, const char *block,
                          const char *host, const char *addr, bool playerHost,
                          uint8_t *slots, uint16_t *gens, int max) {
    const BotHostRecAskedEntry *e =
        recAskedFind(a, block, host, addr, playerHost);
    int i, n;
    if (e == NULL || slots == NULL || gens == NULL) return 0;
    n = e->placeCount < max ? e->placeCount : max;
    for (i = 0; i < n; i++) {
        slots[i] = e->placeSlot[i];
        gens[i] = e->placeGen[i];
    }
    return n;
}
