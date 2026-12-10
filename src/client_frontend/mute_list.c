/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * mute_list.c - the saved list of muted and blocked players. See
 * mute_list.h for the entry kinds, the matching rules and the file format.
 */

#include "mute_list.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "playername_validate.h"
#include "../common/prefs_doc.h"

void muteListInit(MuteList *list) {
    if (!list) return;
    list->entries = NULL;
    list->count = 0;
    list->cap = 0;
    list->version = 0;
}

void muteListFree(MuteList *list) {
    if (!list) return;
    free(list->entries);
    list->entries = NULL;
    list->count = 0;
    list->cap = 0;
}

void muteListClear(MuteList *list) {
    if (!list) return;
    if (list->count != 0) list->version++;
    list->count = 0;
}

const char *muteKindName(MuteKind kind) {
    return kind == MUTE_KIND_WBN ? "wbn" : "name";
}

/* A name an entry can hold: not empty, and short enough to keep whole. */
static bool muteNameUsable(const char *name) {
    if (!name || name[0] == '\0') return false;
    return strlen(name) < MUTE_NAME_MAX;
}

int muteListFind(const MuteList *list, MuteKind kind, const char *name) {
    if (!list || !name || name[0] == '\0') return -1;
    for (int i = 0; i < list->count; i++) {
        const MuteEntry *e = &list->entries[i];
        if (e->kind == kind && playerNameCompare(e->name, name) == 0) {
            return i;
        }
    }
    return -1;
}

const MuteEntry *muteListMatch(const MuteList *list, const char *name,
                               bool verified) {
    int idx = muteListFind(list, verified ? MUTE_KIND_WBN : MUTE_KIND_NAME,
                           name);
    return idx >= 0 ? &list->entries[idx] : NULL;
}

/* Room for one more entry. False at MUTE_LIST_MAX or with no memory. */
static bool muteListGrow(MuteList *list) {
    if (list->count < list->cap) return true;
    if (list->count >= MUTE_LIST_MAX) return false;
    int cap = list->cap ? list->cap * 2 : 16;
    if (cap > MUTE_LIST_MAX) cap = MUTE_LIST_MAX;
    MuteEntry *grown =
        (MuteEntry *)realloc(list->entries, (size_t)cap * sizeof(MuteEntry));
    if (!grown) return false;
    list->entries = grown;
    list->cap = cap;
    return true;
}

bool muteListRemove(MuteList *list, int index) {
    if (!list || index < 0 || index >= list->count) return false;
    memmove(&list->entries[index], &list->entries[index + 1],
            (size_t)(list->count - index - 1) * sizeof(MuteEntry));
    list->count--;
    list->version++;
    return true;
}

bool muteListSet(MuteList *list, MuteKind kind, const char *name,
                 bool chat, bool voice, bool pings, int64_t now,
                 bool removeWhenClear) {
    if (!list || !muteNameUsable(name)) return false;
    const bool anyOn = chat || voice || pings;
    int idx = muteListFind(list, kind, name);
    if (idx >= 0) {
        MuteEntry *e = &list->entries[idx];
        if (!anyOn && removeWhenClear) return muteListRemove(list, idx);
        if (e->chat == chat && e->voice == voice && e->pings == pings) {
            return true;
        }
        e->chat = chat;
        e->voice = voice;
        e->pings = pings;
        list->version++;
        return true;
    }
    /* Nothing to remove, and an all-off entry asked to go away when clear is
     * one there is no reason to add. */
    if (!anyOn && removeWhenClear) return true;
    if (!muteListGrow(list)) return false;
    MuteEntry *e = &list->entries[list->count++];
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->chat = chat;
    e->voice = voice;
    e->pings = pings;
    e->addedAt = now;
    list->version++;
    return true;
}

char *muteListToJson(const MuteList *list) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;
    cJSON *arr = NULL;
    if (!cJSON_AddNumberToObject(root, "version", MUTE_LIST_FILE_VERSION) ||
        !(arr = cJSON_AddArrayToObject(root, "entries"))) {
        cJSON_Delete(root);
        return NULL;
    }
    for (int i = 0; list && i < list->count; i++) {
        const MuteEntry *e = &list->entries[i];
        cJSON *o = cJSON_CreateObject();
        if (!o) { cJSON_Delete(root); return NULL; }
        cJSON_AddItemToArray(arr, o);
        if (!cJSON_AddStringToObject(o, "kind", muteKindName(e->kind)) ||
            !cJSON_AddStringToObject(o, "name", e->name) ||
            !cJSON_AddBoolToObject(o, "chat", e->chat) ||
            !cJSON_AddBoolToObject(o, "voice", e->voice) ||
            !cJSON_AddBoolToObject(o, "pings", e->pings) ||
            !cJSON_AddNumberToObject(o, "addedAt", (double)e->addedAt)) {
            cJSON_Delete(root);
            return NULL;
        }
    }
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    return text;
}

/* A switch read from an entry: absent or not a bool reads as off. */
static bool muteJsonBool(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsBool(v) && cJSON_IsTrue(v);
}

MuteLoadResult muteListFromJson(MuteList *list, const char *json) {
    if (!list) return MUTE_LOAD_CORRUPT;
    muteListClear(list);
    if (!json) return MUTE_LOAD_CORRUPT;
    cJSON *root = cJSON_Parse(json);
    if (!root) return MUTE_LOAD_CORRUPT;
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "entries");
    if (!cJSON_IsObject(root) || !cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        return MUTE_LOAD_CORRUPT;
    }
    bool dropped = false;
    const cJSON *o = NULL;
    cJSON_ArrayForEach(o, arr) {
        const cJSON *kind = cJSON_GetObjectItemCaseSensitive(o, "kind");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(o, "name");
        const cJSON *added = cJSON_GetObjectItemCaseSensitive(o, "addedAt");
        MuteKind k;
        if (!cJSON_IsObject(o) || !cJSON_IsString(kind) ||
            !cJSON_IsString(name) || !muteNameUsable(name->valuestring)) {
            dropped = true;
            continue;
        }
        if (strcmp(kind->valuestring, "wbn") == 0) {
            k = MUTE_KIND_WBN;
        } else if (strcmp(kind->valuestring, "name") == 0) {
            k = MUTE_KIND_NAME;
        } else {
            dropped = true;   /* a kind a later version added */
            continue;
        }
        /* A second entry for the same player: the first one stands. */
        if (muteListFind(list, k, name->valuestring) >= 0) {
            dropped = true;
            continue;
        }
        if (!muteListGrow(list)) {
            dropped = true;   /* past MUTE_LIST_MAX */
            break;
        }
        MuteEntry *e = &list->entries[list->count++];
        memset(e, 0, sizeof(*e));
        e->kind = k;
        snprintf(e->name, sizeof(e->name), "%s", name->valuestring);
        e->chat = muteJsonBool(o, "chat");
        e->voice = muteJsonBool(o, "voice");
        e->pings = muteJsonBool(o, "pings");
        /* A number outside what a time can be (a hand-edited file) reads as
         * 0: converting it to an integer is undefined. Not-a-number fails
         * both comparisons. */
        e->addedAt = 0;
        if (cJSON_IsNumber(added) && added->valuedouble >= 0.0 &&
            added->valuedouble < 9.0e15) {
            e->addedAt = (int64_t)added->valuedouble;
        }
    }
    cJSON_Delete(root);
    list->version++;
    return dropped ? MUTE_LOAD_PARTIAL : MUTE_LOAD_OK;
}

MuteLoadResult muteListLoadFile(MuteList *list, const char *path) {
    if (!list) return MUTE_LOAD_CORRUPT;
    muteListClear(list);
    if (!path) return MUTE_LOAD_MISSING;
    FILE *fp = fopen(path, "rb");
    if (!fp) return MUTE_LOAD_MISSING;
    /* A file the size of a full list is well under a megabyte; one far past
     * it is not a list this code wrote. */
    const long kMaxBytes = 4L * 1024L * 1024L;
    long sz = -1;
    if (fseek(fp, 0, SEEK_END) == 0) sz = ftell(fp);
    if (sz < 0 || sz > kMaxBytes || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return MUTE_LOAD_CORRUPT;
    }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return MUTE_LOAD_CORRUPT; }
    size_t rd = fread(buf, 1, (size_t)sz, fp);
    bool readErr = ferror(fp) != 0;
    fclose(fp);
    if (readErr) { free(buf); return MUTE_LOAD_CORRUPT; }
    buf[rd] = '\0';
    MuteLoadResult r = muteListFromJson(list, buf);
    free(buf);
    return r;
}

bool muteListSaveFile(const MuteList *list, const char *path) {
    if (!list || !path) return false;
    char *text = muteListToJson(list);
    if (!text) return false;
    int ok = prefsDocWriteTextFile(path, text);
    free(text);
    return ok != 0;
}
