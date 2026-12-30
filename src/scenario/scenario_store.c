/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Scenario Store
 *Filename:      scenario_store.c
 *Purpose:
 *  See scenario_store.h.
 *
 *  A save as text is a first line naming the format, then
 *  one line a value:
 *
 *    winbolo-save 1
 *    beat_joshua = true
 *    best_joshua = 245
 *    last = "Joshua"
 *
 *  A line this build cannot read is left out, and a save
 *  with a first line it does not know is not used and never
 *  written over.
 *********************************************************/

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scenario_page.h"   /* scnPageNumberText */
#include "scenario_store.h"

#define SCN_STORE_HEADER "winbolo-save 1"

/* Saves held at once. The one used longest ago makes room for another. */
#define SCN_STORES_MAX 16

#define SCN_STORE_FLUSH_MS 1000

typedef struct {
    char         name[SCN_SAVE_NAME_LEN];   /* "" for a free place */
    bool         dirty;
    bool         sealed;   /* the backend holds something unreadable */
    uint64_t     used;
    int          count;
    char         key[SCN_SAVE_KEYS_MAX][SCN_SAVE_KEY_LEN];
    ScnSaveValue value[SCN_SAVE_KEYS_MAX];
} ScnStore;

static SDL_InitState   s_init;
static SDL_Mutex      *s_lock;
static ScnStore       *s_stores;
static ScnStoreBackend s_backend;
static uint64_t        s_uses;
static uint64_t        s_lastFlush;
static bool            s_dirty;
static SDL_AtomicInt   s_rev;
static char            s_dir[1024];

static bool scnStoreLock(void) {
    if (SDL_ShouldInit(&s_init)) {
        s_lock   = SDL_CreateMutex();
        s_stores = (ScnStore *)calloc(SCN_STORES_MAX, sizeof(*s_stores));
        SDL_SetInitialized(&s_init, true);
    }
    if (s_lock == NULL || s_stores == NULL) return false;
    SDL_LockMutex(s_lock);
    return true;
}

bool scenarioStoreKeyOk(const char *key) {
    size_t n;

    if (key == NULL) return false;
    for (n = 0; key[n] != '\0'; n++) {
        char c = key[n];

        if (n + 1 >= SCN_SAVE_KEY_LEN ||
            !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '.')) {
            return false;
        }
    }
    return n > 0;
}

bool scenarioStoreName(const char *file, char *out, size_t outLen) {
    static const char *const exts[] = { ".scenario.lua", ".scenario", ".lua",
                                        ".map" };
    const char *leaf = file;
    const char *p;
    size_t      n;
    size_t      i;

    if (outLen == 0) return false;
    out[0] = '\0';
    if (file == NULL) return false;
    for (p = file; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') leaf = p + 1;
    }
    n = strlen(leaf);
    for (i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        size_t e = strlen(exts[i]);

        if (n > e && SDL_strcasecmp(leaf + n - e, exts[i]) == 0) {
            n -= e;
            break;
        }
    }
    if (n >= outLen) n = outLen - 1;
    for (i = 0; i < n; i++) {
        char c = leaf[i];

        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
            c = '_';
        }
        out[i] = c;
    }
    out[n] = '\0';
    return n > 0;
}

/* ── The text ───────────────────────────────────────────────────────── */

static size_t scnStoreWrite(const ScnStore *s, char *out, size_t cap) {
    size_t n = (size_t)snprintf(out, cap, "%s\n", SCN_STORE_HEADER);
    int    i;

    for (i = 0; i < s->count; i++) {
        const ScnSaveValue *v = &s->value[i];
        char                line[SCN_SAVE_KEY_LEN + 2 * SCN_SAVE_VALUE_LEN + 8];
        size_t              at;

        at = (size_t)snprintf(line, sizeof(line), "%s = ", s->key[i]);
        if (v->kind == SCN_SAVE_BOOL) {
            at += (size_t)snprintf(line + at, sizeof(line) - at, "%s",
                                   v->number != 0 ? "true" : "false");
        } else if (v->kind == SCN_SAVE_NUMBER) {
            scnPageNumberText(v->number, line + at, sizeof(line) - at);
            at = strlen(line);
        } else {
            const char *t;

            line[at++] = '"';
            for (t = v->text; *t != '\0'; t++) {
                if (*t == '"' || *t == '\\') line[at++] = '\\';
                if (*t == '\n') {
                    line[at++] = '\\';
                    line[at++] = 'n';
                } else {
                    line[at++] = *t;
                }
            }
            line[at++] = '"';
        }
        if (n + at + 2 > cap) break;
        memcpy(out + n, line, at);
        n += at;
        out[n++] = '\n';
        out[n]   = '\0';
    }
    return n;
}

/* One line, which has no line end on it, into a value. */
static bool scnStoreReadValue(const char *t, ScnSaveValue *v) {
    size_t n = 0;
    char  *end;

    memset(v, 0, sizeof(*v));
    if (strcmp(t, "true") == 0 || strcmp(t, "false") == 0) {
        v->kind   = SCN_SAVE_BOOL;
        v->number = t[0] == 't' ? 1 : 0;
        return true;
    }
    if (t[0] != '"') {
        v->kind   = SCN_SAVE_NUMBER;
        v->number = strtod(t, &end);
        return end != t && *end == '\0';
    }
    v->kind = SCN_SAVE_TEXT;
    for (t++; *t != '"'; t++) {
        char c = *t;

        if (c == '\\') {
            c = *++t;
            if (c == 'n') c = '\n';
        }
        if (c == '\0' || n + 1 >= sizeof(v->text)) return false;
        v->text[n++] = c;
    }
    return t[1] == '\0';
}

static bool scnStoreRead(ScnStore *s, char *text) {
    char *line = text;
    bool  first = true;

    while (line != NULL && *line != '\0') {
        char *next = strchr(line, '\n');
        char *eq;
        size_t n;

        if (next != NULL) *next++ = '\0';
        n = strlen(line);
        if (n > 0 && line[n - 1] == '\r') line[n - 1] = '\0';
        if (first) {
            if (strcmp(line, SCN_STORE_HEADER) != 0) return false;
            first = false;
        } else {
            eq = strstr(line, " = ");
            if (eq != NULL && s->count < SCN_SAVE_KEYS_MAX) {
                *eq = '\0';
                if (scenarioStoreKeyOk(line) &&
                    scnStoreReadValue(eq + 3, &s->value[s->count])) {
                    SDL_strlcpy(s->key[s->count], line,
                                sizeof(s->key[s->count]));
                    s->count++;
                }
            }
        }
        line = next;
    }
    return !first;
}

/* ── The saves held ─────────────────────────────────────────────────── */

static void scnStoreKeep(ScnStore *s) {
    char  *text;
    size_t len;

    if (!s->dirty || s->name[0] == '\0') return;
    if (s_backend.store == NULL || s->sealed) {
        s->dirty = false;
        return;
    }
    text = (char *)malloc(SCN_SAVE_TEXT_MAX);
    if (text == NULL) return;
    len = scnStoreWrite(s, text, SCN_SAVE_TEXT_MAX);
    if (s_backend.store(s_backend.ud, s->name, text, len)) s->dirty = false;
    free(text);
}

static void scnStoreKeepAll(void) {
    int i;

    s_dirty = false;
    for (i = 0; i < SCN_STORES_MAX; i++) {
        scnStoreKeep(&s_stores[i]);
        s_dirty = s_dirty || s_stores[i].dirty;
    }
    s_lastFlush = SDL_GetTicks();
}

/* The save of a file, read from the backend when it is not held. NULL for a
 * file with no name. */
static ScnStore *scnStoreOf(const char *file) {
    char      name[SCN_SAVE_NAME_LEN];
    ScnStore *s = NULL;
    int       i;

    if (!scenarioStoreName(file, name, sizeof(name))) return NULL;
    for (i = 0; i < SCN_STORES_MAX; i++) {
        if (strcmp(s_stores[i].name, name) == 0) {
            s_stores[i].used = ++s_uses;
            return &s_stores[i];
        }
        if (s == NULL || s_stores[i].used < s->used) s = &s_stores[i];
    }
    scnStoreKeep(s);
    memset(s, 0, sizeof(*s));
    SDL_strlcpy(s->name, name, sizeof(s->name));
    s->used = ++s_uses;
    if (s_backend.load != NULL) {
        char *text = (char *)malloc(SCN_SAVE_TEXT_MAX + 1);
        int   got  = text == NULL ? -1
                                  : s_backend.load(s_backend.ud, name, text,
                                                   SCN_SAVE_TEXT_MAX);

        if (got > 0) text[got] = '\0';
        if (got < 0 || (got > 0 && !scnStoreRead(s, text))) {
            s->count  = 0;
            s->sealed = true;
        }
        free(text);
    }
    return s;
}

static int scnStoreFind(const ScnStore *s, const char *key) {
    int i;

    for (i = 0; i < s->count; i++) {
        if (strcmp(s->key[i], key) == 0) return i;
    }
    return -1;
}

bool scenarioStoreGet(const char *file, const char *key, ScnSaveValue *out) {
    ScnStore *s;
    int       at = -1;

    memset(out, 0, sizeof(*out));
    if (!scenarioStoreKeyOk(key) || !scnStoreLock()) return false;
    s = scnStoreOf(file);
    if (s != NULL) at = scnStoreFind(s, key);
    if (at >= 0) *out = s->value[at];
    SDL_UnlockMutex(s_lock);
    return at >= 0;
}

const char *scenarioStoreSet(const char *file, const char *key,
                             const ScnSaveValue *v) {
    const char *why = NULL;
    ScnStore   *s;
    int         at;

    if (!scenarioStoreKeyOk(key)) {
        return "a key is 1 to 47 letters, digits, '_' and '.'";
    }
    if (v->kind == SCN_SAVE_TEXT && strlen(v->text) >= SCN_SAVE_VALUE_LEN) {
        return "text is at most 127 characters";
    }
    if (!scnStoreLock()) return "there is no room for a save";
    s = scnStoreOf(file);
    if (s == NULL) {
        why = "this script has no file to name its save after";
    } else {
        at = scnStoreFind(s, key);
        if (v->kind == SCN_SAVE_NONE) {
            if (at >= 0) {
                s->count--;
                memmove(&s->key[at], &s->key[at + 1],
                        sizeof(s->key[0]) * (size_t)(s->count - at));
                memmove(&s->value[at], &s->value[at + 1],
                        sizeof(s->value[0]) * (size_t)(s->count - at));
                s->dirty = s_dirty = true;
                SDL_AddAtomicInt(&s_rev, 1);
            }
        } else if (at < 0 && s->count >= SCN_SAVE_KEYS_MAX) {
            why = "a save holds at most 64 keys";
        } else if (at < 0 || s->value[at].kind != v->kind ||
                   s->value[at].number != v->number ||
                   strcmp(s->value[at].text, v->text) != 0) {
            if (at < 0) {
                at = s->count++;
                SDL_strlcpy(s->key[at], key, sizeof(s->key[at]));
            }
            s->value[at] = *v;
            s->dirty = s_dirty = true;
            SDL_AddAtomicInt(&s_rev, 1);
        }
    }
    SDL_UnlockMutex(s_lock);
    return why;
}

uint32_t scenarioStoreRev(void) {
    return (uint32_t)SDL_GetAtomicInt(&s_rev);
}

bool scenarioStoreText(const char *file, const char *key, char *out,
                       size_t outLen) {
    ScnSaveValue v;

    if (!scenarioStoreGet(file, key, &v)) return false;
    if (v.kind == SCN_SAVE_BOOL) {
        SDL_strlcpy(out, v.number != 0 ? "true" : "false", outLen);
    } else if (v.kind == SCN_SAVE_NUMBER) {
        scnPageNumberText(v.number, out, outLen);
    } else {
        SDL_strlcpy(out, v.text, outLen);
    }
    return true;
}

void scenarioStoreFlush(bool now) {
    if (!scnStoreLock()) return;
    if (s_dirty &&
        (now || SDL_GetTicks() - s_lastFlush >= SCN_STORE_FLUSH_MS)) {
        scnStoreKeepAll();
    }
    SDL_UnlockMutex(s_lock);
}

void scenarioStoreSetBackend(const ScnStoreBackend *b) {
    if (!scnStoreLock()) return;
    scnStoreKeepAll();
    memset(s_stores, 0, SCN_STORES_MAX * sizeof(*s_stores));
    memset(&s_backend, 0, sizeof(s_backend));
    if (b != NULL) s_backend = *b;
    s_dirty = false;
    SDL_AddAtomicInt(&s_rev, 1);
    SDL_UnlockMutex(s_lock);
}

/* ── Files ──────────────────────────────────────────────────────────── */

static void scnStoreFilePath(const char *name, const char *ext, char *out,
                             size_t outLen) {
    snprintf(out, outLen, "%s/%s%s", s_dir, name, ext);
}

static int scnStoreFileLoad(void *ud, const char *name, char *out,
                            size_t cap) {
    char          path[sizeof(s_dir) + SCN_SAVE_NAME_LEN + 8];
    SDL_PathInfo  info;
    SDL_IOStream *io;
    size_t        got;

    (void)ud;
    scnStoreFilePath(name, ".save", path, sizeof(path));
    if (!SDL_GetPathInfo(path, &info)) return 0;
    if (info.size > cap) return -1;
    io = SDL_IOFromFile(path, "rb");
    if (io == NULL) return -1;
    got = SDL_ReadIO(io, out, (size_t)info.size);
    SDL_CloseIO(io);
    return got == (size_t)info.size ? (int)got : -1;
}

/* Written beside the save and moved over it, so a game that ends while it
 * writes leaves the old save whole. */
static bool scnStoreFileStore(void *ud, const char *name, const char *text,
                              size_t len) {
    char          path[sizeof(s_dir) + SCN_SAVE_NAME_LEN + 8];
    char          temp[sizeof(path)];
    SDL_IOStream *io;
    bool          ok;

    (void)ud;
    if (!SDL_CreateDirectory(s_dir)) return false;
    scnStoreFilePath(name, ".save", path, sizeof(path));
    scnStoreFilePath(name, ".tmp", temp, sizeof(temp));
    io = SDL_IOFromFile(temp, "wb");
    if (io == NULL) return false;
    ok = SDL_WriteIO(io, text, len) == len;
    ok = SDL_CloseIO(io) && ok;
    return ok && SDL_RenamePath(temp, path);
}

void scenarioStoreUseFiles(const char *dir) {
    ScnStoreBackend b;
    char            path[sizeof(s_dir)];

    if (dir != NULL) {
        SDL_strlcpy(path, dir, sizeof(path));
    } else {
        char *pref = SDL_GetPrefPath("WinBolo", "WinBolo");

        if (pref == NULL) return;
        snprintf(path, sizeof(path), "%sScenarioSaves", pref);
        SDL_free(pref);
    }
    /* What the backend before this one was owed goes to its own directory. */
    scenarioStoreSetBackend(NULL);
    SDL_strlcpy(s_dir, path, sizeof(s_dir));
    b.load  = scnStoreFileLoad;
    b.store = scnStoreFileStore;
    b.ud    = NULL;
    scenarioStoreSetBackend(&b);
}
